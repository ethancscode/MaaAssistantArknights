#include "FastBattleGame.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <ranges>
#include <thread>
#include <utility>

#include "BattleProcessTask.h"
#include "Config/GeneralConfig.h"
#include "Config/Miscellaneous/AvatarCacheManager.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Utils/Logger.hpp"
#include "Vision/Battle/BattlefieldMatcher.h"
#include "Vision/Matcher.h"

using namespace asst::battle;
using namespace asst::battle::copilot;

static constexpr double SlowedSpeed = 0.2;
static constexpr int LookIntervalMs = 16;
static constexpr int DragHoldMs = 20;
static constexpr int VerifyTimeoutMs = 1500;
static constexpr int MaxStepGapMs = 1000;
static constexpr int UntilMargin = 4;    // pixels on each side that the picture may have moved
static const std::string Stranger = "?"; // no operator has this name

static asst::fast::Pos to_pos(const asst::Point& point)
{
    return { point.x, point.y };
}

static asst::Point center_of(const asst::Rect& rect)
{
    return { rect.x + rect.width / 2, rect.y + rect.height / 2 };
}

static asst::fast::Picture to_picture(const cv::Mat& image)
{
    if (image.empty() || image.type() != CV_8UC3) {
        return {};
    }
    return { image.data, image.cols, image.rows, image.step[0] };
}

static std::vector<asst::fast::Pos> card_positions(const std::vector<DeploymentOper>& opers)
{
    std::vector<asst::fast::Pos> positions;
    for (const auto& oper : opers) {
        positions.emplace_back(to_pos(center_of(oper.rect)));
    }
    return positions;
}

static asst::fast::CardKind card_kind(const DeploymentOper& card, const DeploymentOper& wanted)
{
    // The wanted card could be deployed just before, so it is not on cooldown. Cards that are, such as that of an
    // operator who just retreated, are dark and easily taken for another.
    if (card.role != wanted.role || card.cooling) {
        return asst::fast::CardKind::Other;
    }
    if (card.name.empty()) {
        return asst::fast::CardKind::Unrecognised;
    }
    return card.name == wanted.name ? asst::fast::CardKind::Wanted : asst::fast::CardKind::Other;
}

// How well the picture fits anywhere in the area, at most 1.
static double picture_score(const cv::Mat& image, const asst::Rect& area, const cv::Mat& picture)
{
    asst::Matcher matcher(image, area);
    matcher.set_templ(picture);
    matcher.set_method(asst::MatchMethod::Ccoeff);
    // Below its threshold the matcher returns no score, but every score is to be logged.
    matcher.set_threshold(0.0);
    matcher.set_log_tracing(false);
    const auto result = matcher.analyze();
    return result ? result->score : -1.0;
}

// How well until's picture fits near its place.
static double until_score(const cv::Mat& image, const asst::fast::UntilSpec& until)
{
    const cv::Mat picture(until.h, until.w, CV_8UC3, const_cast<uint8_t*>(until.pixels.data()));
    const asst::Rect area(
        until.x - UntilMargin,
        until.y - UntilMargin,
        until.w + 2 * UntilMargin,
        until.h + 2 * UntilMargin);
    return picture_score(image, area, picture);
}

// The name and a clean picture of the operator on a card that the DP marker partly hides, or nullopt.
static std::optional<std::pair<std::string, cv::Mat>>
    name_covered_card(const DeploymentOper& card, const std::vector<DeploymentOper>& known)
{
    // Cards on cooldown have their own rule, and some summons look alike.
    if (card.cooling || card.role == Role::Drone) {
        return std::nullopt;
    }
    const auto& cached = asst::AvatarCache.get_avatars(card.role);
    std::vector<std::pair<std::string, cv::Mat>> avatars(cached.begin(), cached.end());
    for (const auto& oper : known) {
        if (oper.role == card.role && !oper.name.empty()) {
            avatars.emplace_back(oper.name, oper.avatar);
        }
    }
    const asst::Rect whole(0, 0, card.avatar.cols, card.avatar.rows);
    std::vector<asst::fast::AvatarScore> scores;
    for (const auto& [name, avatar] : avatars) {
        scores.push_back({ name, picture_score(card.avatar, whole, avatar) });
    }
    const auto best = asst::fast::covered_card(scores);
    if (!best) {
        return std::nullopt;
    }
    LogInfo << __FUNCTION__ << scores[*best].name << scores[*best].score;
    return avatars[*best];
}

asst::FastBattleGame::FastBattleGame(BattleProcessTask& task) :
    m_task(task),
    m_started_at(BattleProcessTask::steady_now_ms()),
    m_pause(*this, Config.get_options().fast_battle.resume_retry_ms),
    m_pause_button(to_pos(center_of(Task.get("BattlePause")->specific_rect)))
{
}

asst::FastBattleGame::~FastBattleGame()
{
    try {
        // Stop can end ordinary code anywhere, also between a new reading of the cards and ordinary_code_ran().
        m_cards = card_positions(m_task.m_cur_deployment_opers);
        if (!m_pause.leave() && in_battle()) {
            LogError << __FUNCTION__ << "| gave up, the game may still be paused";
        }
    }
    catch (const std::exception& e) {
        LogError << __FUNCTION__ << "| the game may still be paused:" << e.what();
    }
    catch (...) {
        LogError << __FUNCTION__ << "| the game may still be paused";
    }
}

void asst::FastBattleGame::begin_chain(fast::ChainRange range)
{
    m_times.begin(range);
    m_pause.forget();
    m_attempt.reset();
    m_until_looks = 0;
    m_clean.release();
    // Cards from before the chain, in case BulletTime left one selected.
    m_cards = card_positions(m_task.m_cur_deployment_opers);
    m_usable_card.reset();
    m_selected_card.reset();
}

void asst::FastBattleGame::ordinary_code_ran()
{
    m_pause.pressed_elsewhere();
    m_cards = card_positions(m_task.m_cur_deployment_opers);
}

bool asst::FastBattleGame::wait_normal(const std::function<bool()>& wait)
{
    return fast::wait_despite_misreads(*this, [&] {
        const bool done = wait();
        ordinary_code_ran();
        return done;
    });
}

// ———————————————— screen ————————————————

bool asst::FastBattleGame::refresh_image()
{
    const auto ctrler = m_task.ctrler();

    // Not get_image(): after Stop that returns the old picture.
    if (stop_requested()) {
        return ctrler->screencap_after_stop();
    }
    if (m_connection_lost) {
        return false; // reported already
    }
    if (ctrler->screencap_or_reconnect(__FUNCTION__, &m_reconnect_ms)) {
        return true;
    }
    // It also fails when Stop cuts it short, and then the connection may be fine.
    if (!stop_requested()) {
        LogError << __FUNCTION__ << "| connection lost";
        m_connection_lost = true;
    }
    return false;
}

std::optional<asst::FastBattleGame::Screen> asst::FastBattleGame::take_screen()
{
    // The battle is over only if two screenshots in a row show none: while paused, a wrong "over" would leave
    // the game paused for good.
    for (int attempt = 0; attempt < 2; ++attempt) {
        const int64_t wait_ms = m_last_look_at + LookIntervalMs - now_ms();
        if (wait_ms > 0) {
            // root-cause: polling interval; a new frame is drawn only every 33 ms
            std::this_thread::sleep_for(std::chrono::milliseconds(wait_ms));
        }
        m_last_look_at = now_ms();

        if (!refresh_image()) {
            return std::nullopt;
        }

        Screen screen;
        screen.taken_at = m_last_look_at;
        screen.image = m_task.ctrler()->get_image_cache();
        BattlefieldMatcher analyzer(screen.image);
        analyzer.set_object_of_interest({ .speed_button = true });
        const auto battle = analyzer.analyze();
        if (!battle) {
            continue;
        }
        m_task.m_in_battle = true;

        const auto picture = to_picture(screen.image);
        if (fast::shows_play_icon(picture)) {
            screen.view.icon = fast::PauseIcon::Paused;
        }
        else if (m_task.check_pause_button(screen.image)) {
            screen.view.icon = fast::PauseIcon::Running;
        }
        else {
            screen.view.wheel = fast::find_cancel_button(picture).has_value();
        }
        // The speed button is greyed out while something is selected.
        screen.view.selected = screen.view.icon != fast::PauseIcon::Hidden && !battle->speed_button;
        m_pause.saw(screen.view);
        return screen;
    }

    m_task.m_in_battle = false;
    return std::nullopt;
}

std::optional<asst::FastBattleGame::Screen>
    asst::FastBattleGame::wait_screen(const std::function<bool(const Screen&)>& wanted, int timeout_ms)
{
    struct Waiter final : fast::IWaitScreen
    {
        FastBattleGame& game;
        const std::function<bool(const Screen&)>& wanted;
        std::optional<Screen> screen;
        cv::Mat kept;

        Waiter(FastBattleGame& g, const std::function<bool(const Screen&)>& w) :
            game(g),
            wanted(w)
        {
        }

        Look look() override
        {
            game.m_reconnect_ms = 0;
            screen = game.take_screen();
            return { .taken = screen.has_value(),
                     .wanted = screen && wanted(*screen),
                     .reconnect_ms = game.m_reconnect_ms };
        }

        void keep() override { kept = screen->image; }

        bool still() override { return fast::same_view(to_picture(kept), to_picture(screen->image)); }

        int64_t now_ms() override { return game.now_ms(); }

        bool in_battle() override { return game.in_battle(); }

        bool stop_requested() override { return game.stop_requested(); }

        bool lost_control() override { return game.lost_control(); }
    } waiter(*this, wanted);

    const auto shown_since = fast::wait_until_still(waiter, timeout_ms);
    if (!shown_since) {
        return std::nullopt;
    }
    waiter.screen->shown_since = *shown_since;
    m_pause.result_seen();
    return std::move(waiter.screen);
}

std::optional<asst::fast::PauseView> asst::FastBattleGame::look()
{
    auto screen = take_screen();
    if (!screen) {
        return std::nullopt;
    }
    m_seen = *std::move(screen);
    if (m_seen.view.icon == fast::PauseIcon::Hidden && !m_seen.view.wheel) {
        m_task.check_in_battle(m_seen.image); // closes story dialogs
    }
    return m_seen.view;
}

void asst::FastBattleGame::keep()
{
    m_kept = m_seen.image;
}

bool asst::FastBattleGame::still()
{
    return fast::same_view(to_picture(m_kept), to_picture(m_seen.image));
}

bool asst::FastBattleGame::tap_pause()
{
    LogInfo << __FUNCTION__;
    return send(fast::tap(m_pause_button, Config.get_options().fast_battle.hold_ms));
}

int64_t asst::FastBattleGame::now_ms()
{
    return BattleProcessTask::steady_now_ms();
}

bool asst::FastBattleGame::in_battle()
{
    return m_task.m_in_battle;
}

bool asst::FastBattleGame::stop_requested()
{
    return m_task.need_exit();
}

bool asst::FastBattleGame::connection_lost()
{
    return m_connection_lost;
}

bool asst::FastBattleGame::lost_control()
{
    return m_connection_lost || m_does_not_resume || m_pause.battle_over();
}

// ———————————————— input ————————————————

bool asst::FastBattleGame::send(const std::vector<fast::TouchStep>& steps)
{
    return m_task.ctrler()->run_touch_steps(steps);
}

bool asst::FastBattleGame::send_action(const std::vector<fast::TouchStep>& steps)
{
    const bool sent = send(steps);
    m_pause.touched();
    return sent;
}

std::vector<asst::fast::TouchStep> asst::FastBattleGame::tap(const Point& at) const
{
    return fast::tap(to_pos(at), Config.get_options().fast_battle.hold_ms);
}

bool asst::FastBattleGame::send_through_pause(const std::vector<fast::TouchStep>& steps, int gap_ms)
{
    const bool sent = send(steps);
    m_pause.pressed_in_pairs(sent);
    const int64_t now = now_ms();
    m_ran_until = now;
    if (sent && m_task.m_use_game_clock) {
        m_task.m_game_clock.resume(now - gap_ms);
        m_task.m_game_clock.pause(now);
    }
    return confirm_paused() && sent;
}

void asst::FastBattleGame::note_input(size_t index)
{
    m_times.input(index, now_ms(), m_task.elapsed_time());
}

// ———————————————— pause ————————————————

bool asst::FastBattleGame::confirm_paused()
{
    const int64_t tapped_before = m_pause.last_tap_ms();
    const bool paused = m_pause.pause();
    if (paused && m_pause.last_tap_ms() != tapped_before) {
        m_ran_until = m_pause.last_tap_ms();
        if (m_task.m_use_game_clock) {
            m_task.m_game_clock.pause(m_ran_until);
        }
    }
    return paused;
}

bool asst::FastBattleGame::pause()
{
    LogTraceFunction;

    if (!confirm_paused()) {
        LogWarn << __FUNCTION__ << "| the game did not pause";
        return false;
    }
    if (!clear_selection()) {
        LogWarn << __FUNCTION__ << "| could not clear the selection";
        return false;
    }
    read_hotbar(m_clean);
    return true;
}

bool asst::FastBattleGame::resume()
{
    LogTraceFunction;

    m_clean.release();
    const int64_t tapped_before = m_pause.last_tap_ms();
    if (!m_pause.resume()) {
        if (in_battle()) {
            LogError << __FUNCTION__ << "| could not see the game resume";
            m_does_not_resume = true;
        }
        return false;
    }
    const int64_t now = now_ms();
    const bool tapped = m_pause.last_tap_ms() != tapped_before;
    if (m_task.m_use_game_clock) {
        m_task.m_game_clock.resume(tapped ? m_pause.last_tap_ms() : now);
    }
    m_times.resumed(tapped ? std::make_optional(m_pause.last_tap_ms()) : std::nullopt, now);
    return true;
}

bool asst::FastBattleGame::clear_selection()
{
    m_clean.release();
    return m_pause.clear();
}

void asst::FastBattleGame::cleared()
{
    m_selected_card.reset();
    if (m_attempt && m_attempt->panel == fast::PanelEnd::NotSeen) {
        m_attempt->panel = fast::PanelEnd::ClosedItself;
    }
    m_task.m_in_bullet_time = false;
    m_task.note_game_slowed(false);
    m_clean = m_seen.image;
}

void asst::FastBattleGame::undo()
{
    const auto picture = to_picture(m_seen.image);
    fast::Selection seen { .wheel = m_seen.view.wheel, .selected = m_seen.view.selected };
    std::optional<fast::Pos> card;
    if (seen.selected) {
        seen.retreat_button = fast::shows_retreat_button(picture, to_pos(m_task.m_retreat_button_pos));
        if (const auto cards = find_cards(m_seen.image)) {
            card = fast::raised_card(m_cards, card_positions(*cards));
        }
        if (!card) {
            card = m_selected_card;
        }
        seen.card = card.has_value();
    }

    switch (fast::what_to_undo(seen)) {
    case fast::Undo::Nothing:
        break;
    case fast::Undo::CancelDeployment:
        if (const auto cancel = fast::find_cancel_button(picture)) {
            LogInfo << __FUNCTION__ << "| cancel the deployment";
            send(fast::tap(*cancel, Config.get_options().fast_battle.hold_ms));
        }
        break;
    case fast::Undo::DeselectCard:
        LogInfo << __FUNCTION__ << "| deselect the card";
        send(fast::tap(*card, Config.get_options().fast_battle.hold_ms));
        break;
    case fast::Undo::DeselectOperator:
        LogInfo << __FUNCTION__ << "| deselect the operator";
        if (m_attempt) {
            m_attempt->panel = fast::PanelEnd::StillOpen;
        }
        send(tap(center_of(Task.get("BattleCancelSelection")->specific_rect)));
        break;
    }
}

// ———————————————— steps ————————————————

bool asst::FastBattleGame::card_selected() const
{
    return m_selected_card && !m_clean.empty();
}

bool asst::FastBattleGame::card_usable() const
{
    return m_usable_card.has_value();
}

bool asst::FastBattleGame::read_cards()
{
    if (!clear_selection()) {
        return false;
    }
    read_hotbar(m_clean);
    return true;
}

bool asst::FastBattleGame::step(int frames)
{
    LogTraceFunction;

    if (!fast::enter_step_view(*this)) {
        return false;
    }
    const bool slowed = m_selected_card.has_value();
    const double speed = slowed ? SlowedSpeed : (m_task.m_in_speedup ? 2.0 : 1.0);
    m_task.note_game_slowed(slowed);
    LogInfo << __FUNCTION__ << VAR(frames) << VAR(slowed);

    const auto& options = Config.get_options().fast_battle;
    const int most = fast::frames_within(MaxStepGapMs, speed, options.step_gap_ms);
    while (frames > 0) {
        if (stop_requested()) {
            return false;
        }
        const int now = std::min(frames, most);
        const int gap = fast::gap_for_frames(now, speed, options.step_gap_ms);
        if (!send_through_pause(fast::frame_step(m_pause_button, gap, options.hold_ms), gap)) {
            return false;
        }
        frames -= now;
    }
    note_trigger(m_ran_until);
    return true;
}

bool asst::FastBattleGame::matches(const fast::UntilSpec& until)
{
    LogTraceFunction;

    ++m_until_looks;
    if (!fast::enter_step_view(*this)) {
        return false;
    }
    const bool selected = card_selected();
    if (card_usable() && !selected) {
        LogWarn << __FUNCTION__ << "| no card selected, so the picture cannot match" << VAR(m_until_looks);
        return false;
    }
    const auto screen = wait_screen(
        [&](const Screen& s) { return s.view.icon == fast::PauseIcon::Paused && s.view.selected == selected; },
        VerifyTimeoutMs);
    if (!screen) {
        LogWarn << __FUNCTION__ << "| no usable screenshot" << VAR(m_until_looks);
        // What is selected is not known, so card_selected() must not say so any more.
        m_clean.release();
        return false;
    }

    const double score = until_score(screen->image, until);
    const bool matched = score >= until.threshold;
    LogInfo << __FUNCTION__ << VAR(matched) << VAR(score) << VAR(until.threshold) << VAR(m_until_looks)
            << VAR(selected);
    if (matched) {
        // The screenshots after the first only confirmed that the camera rests.
        note_trigger(screen->shown_since);
        m_until_looks = 0;
    }
    return matched;
}

// ———————————————— actions ————————————————

std::optional<std::vector<DeploymentOper>> asst::FastBattleGame::find_cards(const cv::Mat& image)
{
    if (image.empty()) {
        return std::nullopt;
    }
    BattlefieldMatcher analyzer(image);
    analyzer.set_object_of_interest({ .deployment = true });
    auto result = analyzer.analyze();
    if (!result) {
        return std::nullopt;
    }
    return std::move(result->deployment);
}

asst::fast::CardState asst::FastBattleGame::card_state(const cv::Mat& image, const Attempt& attempt) const
{
    auto opers = find_cards(image);
    if (!opers) {
        return fast::CardState::Unknown;
    }
    name_cards(*opers);
    std::vector<fast::CardKind> cards;
    for (auto& oper : *opers) {
        // Whoever it is, this card was there before, so it is not the wanted one.
        if (oper.name.empty() && !BattleProcessTask::name_card(oper, m_strangers).empty()) {
            oper.name = Stranger;
        }
        cards.emplace_back(card_kind(oper, *attempt.oper));
    }
    return fast::card_state(cards, attempt.cards_before);
}

void asst::FastBattleGame::name_cards(std::vector<DeploymentOper>& cards) const
{
    const auto& known = m_task.m_cur_deployment_opers;
    for (auto& card : cards) {
        if (const auto name = BattleProcessTask::name_card(card, known); !name.empty()) {
            BattleProcessTask::set_card_name(card, name);
        }
        else if (const auto covered = name_covered_card(card, known)) {
            BattleProcessTask::set_card_name(card, covered->first);
            card.avatar = covered->second; // so that later cards are not compared with the marker
        }
    }
}

asst::fast::CardState asst::FastBattleGame::card_after_drag(const cv::Mat& image, const Attempt& attempt)
{
    const auto state = card_state(image, attempt);
    if (state == fast::CardState::Gone) {
        return state; // no need to read the DP
    }
    const auto before = read_dp(attempt.before);
    const auto after = read_dp(image);
    return fast::card_after_drag(state, attempt.oper->role == Role::Drone, before, after);
}

std::optional<int> asst::FastBattleGame::read_dp(const cv::Mat& image)
{
    if (image.empty() || !m_task.update_cost(image)) {
        LogWarn << __FUNCTION__ << "| could not read the DP";
        return std::nullopt;
    }
    return m_task.m_cost;
}

bool asst::FastBattleGame::read_hotbar(const cv::Mat& image)
{
    m_usable_card.reset();
    auto found = find_cards(image);
    if (!found) {
        LogWarn << __FUNCTION__ << "| no hotbar";
        return false;
    }
    m_cards = card_positions(*found);
    const auto usable = std::ranges::find(*found, false, &DeploymentOper::cooling);
    if (usable != found->end()) {
        m_usable_card = to_pos(center_of(usable->rect));
    }

    // Not update_deployment(): for an unknown card it presses pause, which would resume the game here. Strangers are
    // kept apart, so that the ordinary code does not know them either and opens their cards to learn their names.
    name_cards(*found);
    std::vector<DeploymentOper> known;
    std::vector<DeploymentOper> strangers;
    for (auto& card : *found) {
        if (card.name.empty()) {
            LogInfo << __FUNCTION__ << "| unknown card" << card.index;
            card.name = Stranger;
            strangers.emplace_back(std::move(card));
        }
        else {
            m_task.remove_cooling_from_battlefield(card);
            known.emplace_back(std::move(card));
        }
    }
    m_task.m_cur_deployment_opers = std::move(known);
    m_strangers = std::move(strangers);
    return true;
}

std::vector<DeploymentOper>::const_iterator asst::FastBattleGame::find_card(const OperNameTag& name) const
{
    return std::ranges::find_if(std::as_const(m_task.m_cur_deployment_opers), [&](const DeploymentOper& oper) {
        return (name.role == Role::Unknown || oper.role == name.role) && oper.name == name.name;
    });
}

bool asst::FastBattleGame::can_run(size_t index)
{
    LogTraceFunction;

    const Action& action = m_task.get_combat_data().actions.at(index);
    if (!clear_selection()) {
        return false;
    }
    const bool cards_seen = read_hotbar(m_clean);

    if (action.type == ActionType::Deploy) {
        const auto name = m_task.get_name_from_group(action.role, action.name);
        const auto iter = find_card(name);
        if (!cards_seen || iter == m_task.m_cur_deployment_opers.cend() || !iter->available) {
            LogWarn << __FUNCTION__ << "| cannot be deployed now:" << name.name;
            return false;
        }
        return true;
    }

    const auto location = m_task.find_oper_location(action);
    if (!location || !m_task.m_used_tiles.contains(*location)) {
        LogWarn << __FUNCTION__ << "| not on the field:" << action.name;
        return false;
    }
    if (action.type == ActionType::UseSkill && !m_task.is_skill_ready(*location, m_clean)) {
        LogWarn << __FUNCTION__ << "| skill not ready:" << action.name;
        return false;
    }
    return true;
}

bool asst::FastBattleGame::run_paused(size_t index)
{
    LogTraceFunction;

    const Action& action = m_task.get_combat_data().actions.at(index);

    m_attempt.reset();
    bool done = false;
    switch (action.type) {
    case ActionType::Deploy:
        done = deploy(index);
        break;
    case ActionType::UseSkill:
        done = use_skill(index);
        break;
    case ActionType::Retreat:
        done = retreat(index);
        break;
    default:
        LogError << __FUNCTION__ << "| not a chain action" << index;
        break;
    }
    if (done) {
        note_trigger(now_ms()); // of the action after it
    }
    else {
        // The runner resumes next, which clears whatever is left of the action. Then run_normal() checks again.
        LogWarn << __FUNCTION__ << "| the action was not seen to take effect" << index;
    }
    return done;
}

bool asst::FastBattleGame::run_normal(size_t index)
{
    LogTraceFunction;

    const Action& action = m_task.get_combat_data().actions.at(index);

    bool done = false;
    switch (check_attempt(index)) {
    case Earlier::Done:
        LogInfo << __FUNCTION__ << "| already done in the pause" << index;
        done = true;
        break;
    case Earlier::CannotTell:
        LogError << __FUNCTION__ << "| cannot tell whether it was done in the pause, skip it" << index;
        break;
    case Earlier::NotDone:
        m_times.fell_back(index);
        if (action.type == ActionType::Deploy &&
            !wait_normal([&] { return m_task.wait_deployable(action, cv::Mat()); })) {
            break;
        }
        // Stop also ends the wait.
        if (in_battle() && !stop_requested()) {
            note_trigger(now_ms());
            note_input(index);
            done = m_task.perform_action(action, index);
        }
        break;
    }
    if (!done) {
        LogWarn << __FUNCTION__ << "| the action was not done" << index;
    }
    ordinary_code_ran();
    return done;
}

asst::FastBattleGame::Earlier asst::FastBattleGame::check_attempt(size_t index)
{
    if (!m_attempt || m_attempt->index != index) {
        return Earlier::NotDone;
    }
    const Attempt attempt = *std::exchange(m_attempt, std::nullopt);

    if (!attempt.oper) {
        if (!fast::button_worked(attempt.tapped, attempt.panel)) {
            return Earlier::NotDone;
        }
        if (m_task.get_combat_data().actions.at(index).type == ActionType::Retreat) {
            m_task.forget_oper_at(attempt.location);
        }
        return Earlier::Done;
    }

    // resume() left the screen from just before the game went on.
    auto state = card_after_drag(m_clean, attempt);
    if (state == fast::CardState::Unknown) {
        state = find_card_running(attempt);
    }
    switch (state) {
    case fast::CardState::There:
        return Earlier::NotDone;
    case fast::CardState::Gone:
        m_task.record_deployment(attempt.oper->role, attempt.oper->name, attempt.location);
        return Earlier::Done;
    case fast::CardState::Unknown:
        break;
    }
    return Earlier::CannotTell;
}

// The ordinary reading opens unknown cards to learn their names, which only works while the game runs.
asst::fast::CardState asst::FastBattleGame::find_card_running(const Attempt& attempt)
{
    const int64_t start = now_ms();
    while (!stop_requested() && now_ms() - start < VerifyTimeoutMs) {
        if (!m_task.update_deployment()) {
            break;
        }
        std::vector<fast::CardKind> cards;
        for (const auto& oper : m_task.m_cur_deployment_opers) {
            cards.emplace_back(card_kind(oper, *attempt.oper));
        }
        const auto state = fast::card_state(cards, attempt.cards_before);
        if (state != fast::CardState::Unknown) {
            return state;
        }
    }
    return fast::CardState::Unknown;
}

bool asst::FastBattleGame::deploy(size_t index)
{
    const Action& action = m_task.get_combat_data().actions.at(index);
    const auto name = m_task.get_name_from_group(action.role, action.name);
    const auto iter = find_card(name);
    const Point location = action.location.value_or(Point {});
    const auto tile = m_task.m_side_tile_info.find(location);
    if (iter == m_task.m_cur_deployment_opers.cend() || tile == m_task.m_side_tile_info.cend()) {
        LogError << __FUNCTION__ << "| no card or no tile" << name.name << location;
        return false;
    }
    const DeploymentOper oper = *iter;
    const Point card = center_of(oper.rect);
    const Point target = tile->second.pos;

    // One sequence, so that Stop cannot come between placing the operator and setting the direction.
    auto steps = fast::drag(to_pos(card), to_pos(target), Config.get_options().fast_battle.drag_ms, DragHoldMs);
    if (action.direction != DeployDirection::None) {
        const auto [from, to] = m_task.calc_direction_swipe(target, action.direction);
        const auto size = m_task.ctrler()->get_scale_size();
        const fast::Pos end { std::clamp(to.x, 0, size.first - 1), std::clamp(to.y, 0, size.second - 1) };
        const auto turn = fast::drag(to_pos(from), end, Task.get("BattleSwipeOper")->post_delay, DragHoldMs);
        steps.push_back({ fast::TouchStep::Type::Wait, {}, Task.get("BattleUseOper")->post_delay });
        steps.insert(steps.end(), turn.begin(), turn.end());
    }

    m_attempt = Attempt { .index = index,
                          .location = location,
                          .oper = oper,
                          .cards_before = m_cards.size(),
                          .before = m_clean };
    const bool sent = send_action(steps);
    note_input(index);

    const auto screen = wait_screen(
        [&](const Screen& s) {
            return s.view.icon == fast::PauseIcon::Paused && !s.view.selected &&
                   card_after_drag(s.image, *m_attempt) == fast::CardState::Gone;
        },
        VerifyTimeoutMs);
    if (!screen) {
        LogWarn << __FUNCTION__ << "| not placed" << oper.name << VAR(sent);
        return false;
    }
    m_task.record_deployment(oper.role, oper.name, location);
    return true;
}

bool asst::FastBattleGame::select_card()
{
    if (!m_usable_card) {
        LogInfo << __FUNCTION__ << "| no usable card";
        return false;
    }
    m_selected_card = m_usable_card;
    send_action(fast::tap(*m_usable_card, Config.get_options().fast_battle.hold_ms));
    const auto screen = wait_screen(
        [](const Screen& s) { return s.view.icon == fast::PauseIcon::Paused && s.view.selected; },
        VerifyTimeoutMs);
    if (!screen) {
        LogWarn << __FUNCTION__ << "| the card was not selected";
        m_selected_card.reset();
        return false;
    }
    return true;
}

// The game ignores taps on the field while paused, so it has to run for a moment. A selected card slows it.
bool asst::FastBattleGame::select_operator(const Point& location, size_t index)
{
    if (!select_card() && !clear_selection()) {
        return false;
    }
    const bool slowed = m_selected_card.has_value();
    m_times.slowed(index, slowed);
    m_task.note_game_slowed(slowed);

    // With a card selected the camera looks from the side, as when dragging one.
    const auto& tiles = slowed ? m_task.m_side_tile_info : m_task.m_normal_tile_info;
    const auto tile = tiles.find(location);
    if (tile == tiles.cend()) {
        LogError << __FUNCTION__ << "| no tile" << location;
        return false;
    }

    const auto& options = Config.get_options().fast_battle;
    const auto steps =
        fast::select_step(m_pause_button, to_pos(tile->second.pos), options.select_gap_ms, options.hold_ms);
    // Selecting the operator deselects the card. If it did not, the card is still raised and can be seen.
    m_selected_card.reset();
    const bool sent = send_through_pause(steps, options.select_gap_ms);
    m_pause.touched();
    return sent;
}

bool asst::FastBattleGame::press_operator_button(const Point& button, size_t index, const Point& location)
{
    m_attempt = Attempt { .index = index, .location = location };
    m_attempt->tapped = send_action(tap(button));
    note_input(index);
    const auto closed = wait_screen(
        [](const Screen& s) { return s.view.icon == fast::PauseIcon::Paused && !s.view.selected; },
        VerifyTimeoutMs);
    if (!closed) {
        LogWarn << __FUNCTION__ << "| the operator's panel is still open";
        return false;
    }
    m_task.note_game_slowed(false);
    return true;
}

bool asst::FastBattleGame::use_skill(size_t index)
{
    const Action& action = m_task.get_combat_data().actions.at(index);
    const auto location = m_task.find_oper_location(action);
    if (!location || !select_operator(*location, index)) {
        return false;
    }
    const auto selected = wait_screen(
        [&](const Screen& s) {
            return s.view.icon == fast::PauseIcon::Paused && s.view.selected &&
                   BattleProcessTask::is_skill_button_ready(
                       m_task.get_top_view(s.image, true, m_task.m_has_multi_stages));
        },
        VerifyTimeoutMs);
    if (!selected) {
        LogWarn << __FUNCTION__ << "| no ready skill button" << action.name;
        return false;
    }
    return press_operator_button(m_task.m_skill_button_pos, index, *location);
}

bool asst::FastBattleGame::retreat(size_t index)
{
    const Action& action = m_task.get_combat_data().actions.at(index);
    const auto location = m_task.find_oper_location(action);
    if (!location || !select_operator(*location, index)) {
        return false;
    }
    const auto selected = wait_screen(
        [&](const Screen& s) {
            return s.view.icon == fast::PauseIcon::Paused && s.view.selected &&
                   fast::shows_retreat_button(to_picture(s.image), to_pos(m_task.m_retreat_button_pos));
        },
        VerifyTimeoutMs);
    if (!selected) {
        LogWarn << __FUNCTION__ << "| no retreat button" << action.name;
        return false;
    }
    if (!press_operator_button(m_task.m_retreat_button_pos, index, *location)) {
        return false;
    }
    m_task.forget_oper_at(*location);
    return true;
}

int asst::FastBattleGame::since_start(int64_t at) const
{
    return at < 0 ? -1 : static_cast<int>(at - m_started_at);
}

json::object asst::FastBattleGame::start_time() const
{
    return json::object { { "started_ms", since_start(BattleProcessTask::steady_now_ms()) } };
}

json::object asst::FastBattleGame::timing(size_t index, fast::ActionOutcome outcome) const
{
    const fast::ActionTimes times = m_times.report(index, outcome);
    return json::object {
        { "trigger_ms", since_start(times.trigger_at) },
        { "input_ms", since_start(times.input_at) },
        { "game_ms", times.input_game_ms },
        { "unpaused_ms", since_start(times.unpaused_at) },
        { "resumed_ms", since_start(times.resumed_at) },
        { "outcome", std::string(fast::outcome_name(outcome)) },
        { "slowed", times.slowed },
    };
}
