#include "FastBattleGame.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <ranges>
#include <thread>
#include <utility>

#include "BattleProcessTask.h"
#include "Config/GeneralConfig.h"
#include "Config/Miscellaneous/AvatarCacheManager.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "FastBattle/DpBar.h"
#include "Utils/Logger.hpp"
#include "Vision/Battle/BattlefieldMatcher.h"
#include "Vision/Matcher.h"
#include "Vision/RegionOCRer.h"

using namespace asst::battle;
using namespace asst::battle::copilot;

static constexpr double SlowedSpeed = 0.2;
static constexpr int LookIntervalMs = 16;
static constexpr int DragHoldMs = 20;
static constexpr int VerifyTimeoutMs = 1500;
static constexpr int MaxStepGapMs = 1000;
static constexpr int MaxMissedSelects = 30; // in about 20 frames an operator that was just deployed can be selected
static constexpr int TimedMargin = 10;      // frames left after a timed part, for its error and for opening the panel
static constexpr int UntilMargin = 4;       // pixels on each side that the picture may have moved
static const std::string Stranger = "?";    // no operator has this name

static double frames_in(int64_t ms, double speed)
{
    return static_cast<double>(ms) * speed * asst::fast::FramesPerSecond / 1000;
}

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

// How well the known operators of its role fit this card, apart from the place where the DP marker can lie.
static std::vector<asst::fast::AvatarScore>
    score_covered_card(const DeploymentOper& card, const std::vector<DeploymentOper>& known)
{
    // The red marker with its glow, in the middle of the top. The saved pictures must be cropped too: the ordinary code
    // learns an operator from the card as it is then, often with the marker on it, and it has to keep doing so, because
    // it compares whole cards.
    static constexpr int MarkerRows = 24;

    std::vector<asst::fast::AvatarScore> scores;
    // Cards on cooldown have their own rule, and some summons look alike.
    if (card.cooling || card.role == Role::Drone) {
        return scores;
    }
    const auto add = [&](const std::string& name, const cv::Mat& avatar) {
        if (avatar.cols == card.avatar.cols && avatar.rows == card.avatar.rows && avatar.rows > MarkerRows) {
            const asst::Rect rest(0, MarkerRows, avatar.cols, avatar.rows - MarkerRows);
            scores.push_back({ name, picture_score(card.avatar, rest, avatar(asst::make_rect<cv::Rect>(rest))) });
        }
    };
    for (const auto& [name, avatar] : asst::AvatarCache.get_avatars(card.role)) {
        add(name, avatar);
    }
    for (const auto& oper : known) {
        if (oper.role == card.role && !oper.cooling && !oper.name.empty()) {
            add(oper.name, oper.avatar);
        }
    }
    return scores;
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
    m_running_since.reset();
    m_pause.forget();
    m_attempt.reset();
    m_until_looks = 0;
    m_clean.release();
    m_at_rest = false;
    m_panel.reset();
    m_dp_before.reset();
    // Cards from before the chain, in case BulletTime left one selected.
    m_cards = card_positions(m_task.m_cur_deployment_opers);
    m_usable_card.reset();
    m_selected_card.reset();
}

void asst::FastBattleGame::ordinary_code_ran()
{
    m_pause.pressed_elsewhere();
    m_at_rest = false;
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
    note_bar(*waiter.screen);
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
    m_at_rest = false;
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

std::optional<double> asst::FastBattleGame::send_through_pause(const std::vector<fast::TouchStep>& steps, int gap_ms)
{
    m_bar_frame.reset();
    const bool sent = send(steps);
    m_pause.pressed_in_pairs(sent);
    const int64_t now = now_ms();
    m_ran_until = now;
    m_running_since = now; // counts only if the last tap was missed, so that the game has to be paused now
    if (sent && m_task.m_use_game_clock) {
        m_task.m_game_clock.resume(now - gap_ms);
        m_task.m_game_clock.pause(now);
    }
    const auto ran_on = confirm_paused();
    if (ran_on && !sent) {
        count_ran(*ran_on);
        return std::nullopt;
    }
    return ran_on;
}

void asst::FastBattleGame::note_input(size_t index)
{
    m_times.input(index, now_ms(), m_task.elapsed_time());
}

// ———————————————— pause ————————————————

std::optional<double> asst::FastBattleGame::confirm_paused()
{
    const int64_t tapped_before = m_pause.last_tap_ms();
    if (!m_pause.pause()) {
        return std::nullopt;
    }
    double ran = 0.0;
    if (m_pause.last_tap_ms() != tapped_before) {
        m_ran_until = m_pause.last_tap_ms();
        if (m_running_since) {
            ran = frames_in(m_ran_until - *m_running_since, m_task.m_game_slowed ? SlowedSpeed : normal_speed());
        }
        if (m_task.m_use_game_clock) {
            if (m_running_since) {
                // After a step the clock stands still already, but the last tap was missed and the game ran on.
                m_task.m_game_clock.resume(*m_running_since);
            }
            m_task.m_game_clock.pause(m_ran_until);
        }
    }
    m_running_since.reset();
    return ran;
}

bool asst::FastBattleGame::pause()
{
    LogTraceFunction;

    const auto ran = confirm_paused();
    if (!ran) {
        LogWarn << __FUNCTION__ << "| the game did not pause";
        return false;
    }
    count_ran(*ran);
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
    if (tapped || !m_running_since) {
        m_running_since = tapped ? m_pause.last_tap_ms() : now;
    }
    m_at_rest = false; // also if it was running already
    return true;
}

bool asst::FastBattleGame::clear_selection()
{
    m_clean.release();
    m_at_rest = false;
    m_bar_frame.reset();
    return m_pause.clear();
}

bool asst::FastBattleGame::clean_screen()
{
    return (m_at_rest && !m_clean.empty()) || clear_selection();
}

void asst::FastBattleGame::cleared()
{
    if (m_attempt && m_attempt->panel == fast::PanelEnd::NotSeen) {
        m_attempt->panel = fast::PanelEnd::ClosedItself;
    }
    accept_clean(m_seen);
    note_bar(m_seen);
}

void asst::FastBattleGame::accept_clean(const Screen& screen)
{
    m_selected_card.reset();
    m_panel.reset();
    m_task.m_in_bullet_time = false;
    m_task.note_game_slowed(false);
    m_clean = screen.image;
    m_clean_at = screen.taken_at;
    m_at_rest = true;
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
    if (!clean_screen()) {
        return false;
    }
    read_hotbar(m_clean);
    return true;
}

bool asst::FastBattleGame::step(int frames)
{
    LogTraceFunction;

    if (!fast::enter_step_view(*this) || !run_frames(frames, m_selected_card.has_value())) {
        return false;
    }
    note_trigger(m_ran_until);
    return true;
}

bool asst::FastBattleGame::run_frames(int frames, bool slowed)
{
    const double speed = slowed ? SlowedSpeed : normal_speed();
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
        const auto ran_on = send_through_pause(fast::frame_step(m_pause_button, gap, options.hold_ms), gap);
        if (!ran_on) {
            return false;
        }
        count_stepped(now);
        count_ran(*ran_on);
        frames -= now;
    }
    return true;
}

bool asst::FastBattleGame::waits_timed(const Action& action) const
{
    return action.fast.expect_frames && !m_task.m_in_speedup; // not measured at 2x speed
}

bool asst::FastBattleGame::run_timed(int frames)
{
    // This also closes the operator's panel and deselects the card, which would slow the game.
    if (!clean_screen() || stop_requested()) {
        return false;
    }
    const auto bar_before = m_bar_frame;
    const cv::Mat before = m_clean;
    const int gap = fast::timed_gap(frames);
    const auto steps = fast::frame_step(m_pause_button, gap, Config.get_options().fast_battle.hold_ms);
    const auto ran_on = send_through_pause(steps, gap);
    const double expected = frames + ran_on.value_or(0.0);
    if (!ran_on || !clean_screen()) {
        count_ran(expected);
        return false;
    }
    bool part_ran = true;
    if (*ran_on > 0.0) {
        const auto dp_before = read_dp(before);
        const auto dp_after = read_dp(m_clean);
        part_ran = fast::timed_part_ran(dp_before, dp_after, frames);
        LogWarn << __FUNCTION__ << "| a pause tap was missed" << VAR(part_ran) << VAR(frames) << VAR(*ran_on)
                << VAR(dp_before.value_or(-1)) << VAR(dp_after.value_or(-1));
    }
    if (!part_ran && m_task.m_use_game_clock) {
        m_task.m_game_clock.take_back(gap);
    }
    count_by_bar(bar_before, m_clean, part_ran ? expected : *ran_on);
    m_after_timed = true;
    m_timed_ended = true;
    return true;
}

double asst::FastBattleGame::normal_speed() const
{
    return m_task.m_in_speedup ? 2.0 : 1.0;
}

void asst::FastBattleGame::count_stepped(int frames)
{
    m_times.stepped(frames);
    m_frames += frames;
}

void asst::FastBattleGame::count_ran(double frames)
{
    m_times.ran(frames);
    m_frames += frames;
}

void asst::FastBattleGame::note_bar(const Screen& screen)
{
    const bool paused = screen.view.icon == fast::PauseIcon::Paused;
    m_bar_frame = paused ? fast::bar_frame(to_picture(screen.image)) : std::nullopt;
}

void asst::FastBattleGame::count_by_bar(std::optional<int> bar_before, const cv::Mat& image, double expected)
{
    const auto dp = read_dp(image);
    const auto frames = fast::frames_by_bar(bar_before, m_bar_frame, dp, expected);
    if (frames) {
        LogInfo << __FUNCTION__ << VAR(*frames) << VAR(expected);
        count_stepped(*frames);
        return;
    }
    if (!bar_before) {
        LogInfo << __FUNCTION__ << "| the DP bar was not read before, so the planned time counts" << VAR(expected);
    }
    else if (dp == fast::FullDp) {
        LogInfo << __FUNCTION__ << "| the DP is full and its bar stands still, so the planned time counts"
                << VAR(expected);
    }
    else {
        LogWarn << __FUNCTION__ << "| the DP bar does not fit" << VAR(*bar_before) << VAR(m_bar_frame.value_or(-1))
                << VAR(expected);
    }
    count_ran(expected);
}

void asst::FastBattleGame::note_finished(const Action& action, bool done)
{
    m_times.done(now_ms());
    if (done && action.type == ActionType::Deploy && action.location) {
        m_deployed_at.insert_or_assign(*action.location, m_frames);
    }
}

bool asst::FastBattleGame::wait_step(int frames)
{
    if (m_select_missed) {
        return true; // the next try to select the operator lets the game run
    }
    const bool on_panel = m_panel.has_value();
    if (!run_frames(frames, on_panel)) {
        return false;
    }
    m_stepped += frames;
    // The screenshot that showed the game paused again is enough: the camera did not move. If the picture was still
    // from before the step, what is waited for is seen at the next look, one step late, but never too early.
    m_panel.reset();
    if (m_seen.view.icon == fast::PauseIcon::Paused && m_seen.view.selected == on_panel) {
        if (on_panel) {
            m_panel = m_seen;
        }
        else {
            accept_clean(m_seen);
        }
    }
    return true;
}

int asst::FastBattleGame::frames_to_spare(size_t index, int waited)
{
    if (m_select_missed) {
        return 0; // the next try to select the operator lets the game run
    }
    const Action& action = m_task.get_combat_data().actions.at(index);
    const auto location = action.type == ActionType::UseSkill ? m_task.find_oper_location(action) : std::nullopt;
    const auto deployed = location ? since_deployed(*location) : std::nullopt;
    const bool timed = waits_timed(action);
    double left = 0.0;
    bool sure = true;
    if (action.fast.expect_frames) {
        left = *action.fast.expect_frames - m_times.frames();
        // A timed part does not watch the map, so an operator that is landing does not matter.
        if (!timed && !fast::can_run_to_expected(left, deployed)) {
            return 0;
        }
    }
    else {
        // The numbers change about once a second.
        if (m_stepped < m_read_points_at) {
            return 0;
        }
        // If the action waits for cost_changes too, it still cannot be done before it has these. A single wrong reading
        // could set a whole stretch, so the screen after the next step has to show the same number.
        const auto seen = missing_points(action);
        const auto missing = m_shown.read(seen);
        if (missing || !seen) {
            m_read_points_at = m_stepped + fast::FramesPerSecond;
        }
        if (!missing) {
            return 0;
        }
        m_estimate.read(*missing, m_times.frames());
        left = m_estimate.frames_left();
        sure = m_estimate.rate_known();
        const bool steady = fast::points_are_steady(m_estimate, deployed);
        LogInfo << __FUNCTION__ << action.name << VAR(*missing) << VAR(left) << VAR(sure) << VAR(steady);
        if (!steady) {
            return 0;
        }
    }
    int frames = timed ? fast::timed_frames(left, TimedMargin) : fast::stretch_frames(left, sure);
    if (action.type == ActionType::UseSkill && action.timeout_ms >= 0) {
        const int until_timeout = action.timeout_ms / 1000 * fast::FramesPerSecond - waited;
        frames = std::clamp(until_timeout, 0, frames);
    }
    return frames;
}

bool asst::FastBattleGame::run_on(size_t index, int frames)
{
    LogTraceFunction;
    const Action& action = m_task.get_combat_data().actions.at(index);
    const bool timed = waits_timed(action);
    LogInfo << __FUNCTION__ << VAR(index) << VAR(frames) << VAR(timed);

    m_stepped = 0;
    m_read_points_at = 0;
    m_shown = {};
    m_watch_panel = false;
    if (timed) {
        return run_timed(frames);
    }

    struct Running final : fast::IRunningGame
    {
        FastBattleGame& game;
        const Action& action;
        std::optional<Screen> screen;

        Running(FastBattleGame& g, const Action& a) :
            game(g),
            action(a)
        {
        }

        bool look() override
        {
            screen = game.take_screen();
            return screen.has_value();
        }

        bool reason_shows() override { return game.reason_shows(action, screen->image); }

        int64_t now_ms() override { return game.now_ms(); }

        bool in_battle() override { return game.in_battle(); }

        bool stop_requested() override { return game.stop_requested(); }

        bool lost_control() override { return game.lost_control(); }
    } running(*this, action);

    // This also closes the operator's panel, which would slow the game.
    if (!resume()) {
        return false;
    }
    const double ms = frames * 1000 / (fast::FramesPerSecond * normal_speed());
    switch (fast::watch_stretch(running, *m_running_since + static_cast<int64_t>(ms))) {
    case fast::StretchEnd::Over:
        break;
    case fast::StretchEnd::ReasonShows:
        LogInfo << __FUNCTION__ << "| earlier than expected" << running.action.name;
        note_trigger(running.screen->taken_at);
        m_reason_missing = false;
        break;
    case fast::StretchEnd::Cut:
        LogWarn << __FUNCTION__ << "| cut short" << index;
        return false; // the game is running, which is how every way out leaves it
    }
    return pause();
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
    std::vector<std::string> taken;
    std::vector<size_t> unnamed;
    std::vector<std::vector<fast::AvatarScore>> scores;
    for (size_t i = 0; i < cards.size(); ++i) {
        if (const auto name = BattleProcessTask::name_card(cards[i], known); !name.empty()) {
            BattleProcessTask::set_card_name(cards[i], name);
            taken.emplace_back(name);
        }
        else {
            unnamed.emplace_back(i);
            scores.emplace_back(score_covered_card(cards[i], known));
        }
    }
    const auto names = fast::name_covered_cards(scores, taken);
    for (size_t i = 0; i < unnamed.size(); ++i) {
        if (names[i]) {
            const double score = std::ranges::max_element(scores[i], {}, &fast::AvatarScore::score)->score;
            LogInfo << __FUNCTION__ << "| partly hidden card" << unnamed[i] << *names[i] << VAR(score);
            BattleProcessTask::set_card_name(cards[unnamed[i]], *names[i]);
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
    std::vector<bool> cooling;
    for (const auto& card : *found) {
        cooling.push_back(card.cooling);
    }
    if (const auto usable = fast::card_to_tap(cooling)) {
        m_usable_card = m_cards.at(*usable);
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

void asst::FastBattleGame::remember_dp()
{
    // In the pause, this is the screen that showed the action done.
    if (m_at_rest && !m_clean.empty()) {
        m_dp_before = read_dp(m_clean);
    }
    else {
        const auto screen = take_screen();
        m_dp_before = screen ? read_dp(screen->image) : std::nullopt;
    }
    LogInfo << __FUNCTION__ << VAR(m_dp_before.has_value()) << VAR(m_dp_before.value_or(0));
}

bool asst::FastBattleGame::dp_has_changed(const Action& action, const cv::Mat& image)
{
    const int change = action.fast.cost_changes;
    if (change == 0) {
        return true;
    }
    const auto now = read_dp(image);
    return now && m_dp_before && fast::dp_changed(*m_dp_before, *now, change);
}

bool asst::FastBattleGame::reason_shows(const Action& action, const cv::Mat& image)
{
    if (!dp_has_changed(action, image)) {
        return false;
    }
    if (action.type == ActionType::UseSkill) {
        const auto location = m_task.find_oper_location(action);
        return location && m_task.is_skill_ready(*location, image);
    }
    if (action.type == ActionType::Deploy) {
        auto cards = find_cards(image);
        if (!cards) {
            return false;
        }
        name_cards(*cards);
        const auto name = m_task.get_name_from_group(action.role, action.name);
        return std::ranges::any_of(*cards, [&](const DeploymentOper& card) {
            return (name.role == Role::Unknown || card.role == name.role) && card.name == name.name && card.available;
        });
    }
    return true;
}

std::optional<int> asst::FastBattleGame::missing_points(const Action& action)
{
    if (action.type == ActionType::UseSkill) {
        const auto points = m_panel ? read_skill_points(m_panel->image) : std::nullopt;
        return points ? std::make_optional(points->need - points->have) : std::nullopt;
    }
    if (action.type != ActionType::Deploy) {
        return std::nullopt;
    }
    const auto card = find_card(m_task.get_name_from_group(action.role, action.name));
    if (card == m_task.m_cur_deployment_opers.cend() || card->available || card->cooling) {
        return std::nullopt; // DP is not what it waits for
    }
    const auto cost = read_cost(*card, m_clean);
    const auto dp = cost ? read_dp(m_clean) : std::nullopt;
    return dp && *cost > *dp ? std::make_optional(*cost - *dp) : std::nullopt;
}

std::optional<double> asst::FastBattleGame::since_deployed(const Point& location) const
{
    const auto at = m_deployed_at.find(location);
    return at == m_deployed_at.end() ? std::nullopt : std::make_optional(m_frames - at->second);
}

std::optional<asst::fast::SkillPoints> asst::FastBattleGame::read_skill_points(const cv::Mat& image) const
{
    // Below the skill button as seen from above, right of the lightning. It lies there on every map, and is level.
    static const Rect PointsRect(352, 449, 84, 26);

    RegionOCRer analyzer(m_task.get_top_view(image, true, m_task.m_has_multi_stages), PointsRect);
    analyzer.set_replace(Task.get<OcrTaskInfo>("NumberOcrReplace")->replace_map);
    analyzer.set_use_char_model(true);
    const auto text = analyzer.analyze();
    return text ? fast::parse_skill_points(text->text) : std::nullopt;
}

std::optional<int> asst::FastBattleGame::read_cost(const DeploymentOper& card, const cv::Mat& image) const
{
    BattlefieldMatcher analyzer(image);
    analyzer.set_object_of_interest({ .deployment = true, .oper_cost = true });
    const auto result = analyzer.analyze();
    if (!result) {
        return std::nullopt;
    }
    const auto same = std::ranges::find_if(result->deployment, [&](const DeploymentOper& oper) {
        return oper.rect.x == card.rect.x;
    });
    return same != result->deployment.end() && same->cost >= 0 ? std::make_optional(same->cost) : std::nullopt;
}

asst::fast::Ready asst::FastBattleGame::can_run(size_t index, int waited)
{
    LogTraceFunction;

    const Action& action = m_task.get_combat_data().actions.at(index);
    if (waited == 0) {
        m_reason_missing = false;
        m_watch_panel = false;
        m_missed_selects = 0;
        m_stepped = 0;
        m_read_points_at = 0;
        m_urgent = true;
        m_after_timed = false;
        m_timed_ended = false;
        m_estimate = {};
        m_shown = {};
    }
    const bool timed_ended = std::exchange(m_timed_ended, false);
    m_select_missed = false;
    if (action.fast.cost_changes != 0 && !m_dp_before) {
        LogWarn << __FUNCTION__ << "| the DP after the action before is not known" << index;
        return fast::Ready::Never;
    }

    const bool deploys = action.type == ActionType::Deploy;
    auto ready = deploys ? can_deploy(action, waited) : can_press(action, index, waited);
    if (ready == fast::Ready::NotYet && action.type == ActionType::UseSkill && action.timeout_ms >= 0 &&
        waited * 1000 / fast::FramesPerSecond >= action.timeout_ms) {
        ready = fast::Ready::Never;
    }
    if (ready != fast::Ready::Yes) {
        LogInfo << __FUNCTION__ << "| not ready" << action.name << VAR(waited) << VAR(m_missed_selects)
                << "gives up:" << (ready == fast::Ready::Never);
    }
    else if (timed_ended) {
        LogWarn << __FUNCTION__ << "|" << action.name << "was ready earlier than expect_frames"
                << VAR(m_times.frames()) << VAR(action.fast.expect_frames.value_or(0));
    }
    return ready;
}

asst::fast::Ready asst::FastBattleGame::can_deploy(const Action& action, int waited)
{
    if (!clean_screen()) {
        return fast::Ready::Never;
    }
    const auto name = m_task.get_name_from_group(action.role, action.name);
    if (!read_hotbar(m_clean) || find_card(name) == m_task.m_cur_deployment_opers.cend()) {
        // It can come back from the field or be hidden for a moment, but an unknown card stays unknown in the pause.
        const int longest = fast::ExactWaitFrames + action.fast.expect_frames.value_or(0);
        return waited < longest ? fast::Ready::NotYet : fast::Ready::Never;
    }
    if (!find_card(name)->available || !dp_has_changed(action, m_clean)) {
        m_reason_missing = true;
        return fast::Ready::NotYet;
    }
    if (m_reason_missing) {
        note_trigger(m_clean_at);
    }
    return fast::Ready::Yes;
}

// Waits for the last part with the operator's panel open, so that no frame passes between the reason and the tap on the
// button.
asst::fast::Ready asst::FastBattleGame::can_press(const Action& action, size_t index, int waited)
{
    const auto location = m_task.find_oper_location(action);
    if (!location || !m_task.m_used_tiles.contains(*location)) {
        LogWarn << __FUNCTION__ << "| not on the field:" << action.name;
        return fast::Ready::Never;
    }
    const bool is_skill = action.type == ActionType::UseSkill;

    // A long wait goes on with nothing selected, because that lets more time pass between two screenshots.
    const bool long_wait = m_stepped >= fast::PanelWaitFrames && !m_watch_panel;
    // The map also tells how to open a skill's panel, and with expect_frames whether any panel is needed yet. After a
    // missed tap nothing has changed.
    const bool ask_map = !m_panel && m_missed_selects == 0 && (is_skill || action.fast.expect_frames);
    if (long_wait || ask_map) {
        if (!clean_screen()) {
            return fast::Ready::Never;
        }
        const bool shows = reason_shows(action, m_clean);
        if (!shows && (long_wait || (action.fast.expect_frames && frames_to_spare(index, waited) > 0))) {
            m_reason_missing = true;
            return fast::Ready::NotYet;
        }
        if (shows && m_reason_missing) {
            note_trigger(m_clean_at);
            m_reason_missing = false;
        }
        m_watch_panel = m_watch_panel || long_wait;

        const fast::SelectReason reason { .retreat = !is_skill,
                                          .skill_shows_ready = is_skill && m_task.is_skill_ready(*location, m_clean),
                                          .since_deployed = since_deployed(*location),
                                          .after_timed = m_after_timed };
        // While it is stepped, the reason can come any moment.
        m_urgent = m_stepped > 0 || fast::select_is_urgent(reason);
    }

    if (!m_panel) {
        const auto opened = open_panel(*location, index, m_urgent);
        if (opened != fast::Ready::Yes) {
            m_select_missed = opened == fast::Ready::NotYet;
            return ++m_missed_selects < MaxMissedSelects ? opened : fast::Ready::Never;
        }
        m_missed_selects = 0;
    }
    const cv::Mat& image = m_panel->image;
    const bool button = is_skill ? skill_button_ready(image)
                                 : fast::shows_retreat_button(to_picture(image), to_pos(m_task.m_retreat_button_pos));
    if (!button || !dp_has_changed(action, image)) {
        m_reason_missing = true;
        return fast::Ready::NotYet;
    }
    if (m_reason_missing) {
        note_trigger(m_panel->taken_at);
    }
    return fast::Ready::Yes;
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
        done = press_operator_button(m_task.m_skill_button_pos, index);
        break;
    case ActionType::Retreat:
        done = retreat(index);
        break;
    default:
        LogError << __FUNCTION__ << "| not a chain action" << index;
        break;
    }
    if (done) {
        m_dp_before.reset(); // run_normal() still needs it if this failed
        note_finished(action, true);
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
        if (action.fast.cost_changes != 0 && !wait_normal([&] { return wait_dp_changed(action); })) {
            break;
        }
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
    m_dp_before.reset();
    m_until_looks = 0;
    ordinary_code_ran();
    // The action after it is tried in a new pause, and until then the game runs.
    note_finished(action, done);
    m_running_since = now_ms();
    return done;
}

bool asst::FastBattleGame::wait_dp_changed(const Action& action)
{
    LogTraceFunction;

    while (!stop_requested()) {
        const cv::Mat image = m_task.ctrler()->get_image();
        if (!m_task.check_in_battle(image)) {
            return false;
        }
        if (!m_dp_before) {
            m_dp_before = read_dp(image); // better late than never
        }
        if (dp_has_changed(action, image)) {
            return true;
        }
        m_task.do_strategic_action(image);
    }
    return false;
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
    accept_clean(*screen);
    m_task.record_deployment(oper.role, oper.name, location);
    return true;
}

bool asst::FastBattleGame::select_card()
{
    if (!m_usable_card) {
        LogInfo << __FUNCTION__ << "| no card";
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

bool asst::FastBattleGame::skill_button_ready(const cv::Mat& image) const
{
    return BattleProcessTask::is_skill_button_ready(m_task.get_top_view(image, true, m_task.m_has_multi_stages));
}

// The game ignores taps on the field while paused, so it has to run for a moment. A selected card slows it.
asst::fast::Ready asst::FastBattleGame::open_panel(const Point& location, size_t index, bool urgent)
{
    // With a card selected the camera looks from the side, as when dragging one.
    const auto side = m_task.m_side_tile_info.find(location);
    const auto normal = m_task.m_normal_tile_info.find(location);
    if (side == m_task.m_side_tile_info.cend() || normal == m_task.m_normal_tile_info.cend()) {
        LogError << __FUNCTION__ << "| no tile" << location;
        return fast::Ready::Never;
    }
    const auto side_pos = [&](const Point& tile) {
        const auto iter = m_task.m_side_tile_info.find(tile);
        return iter == m_task.m_side_tile_info.cend() ? std::nullopt : std::make_optional(to_pos(iter->second.pos));
    };
    const auto in_card_view = urgent ? fast::card_view_target(
                                           to_pos(side->second.pos),
                                           side_pos({ location.x - 1, location.y }),
                                           side_pos({ location.x + 1, location.y }))
                                     : std::nullopt;
    if (in_card_view ? !fast::enter_step_view(*this) : !clean_screen()) {
        return fast::Ready::Never;
    }
    const bool slowed = m_selected_card.has_value();
    m_times.slowed(index, slowed);
    m_task.note_game_slowed(slowed);

    const fast::Pos target = slowed ? *in_card_view : to_pos(normal->second.pos);
    const auto& options = Config.get_options().fast_battle;
    const auto steps = fast::select_step(m_pause_button, target, options.select_gap_ms, options.hold_ms);
    m_selected_card.reset(); // selecting the operator deselects it
    LogInfo << __FUNCTION__ << "| select" << location << VAR(target.x) << VAR(target.y) << VAR(slowed);
    const auto bar_before = m_bar_frame;
    const auto ran_on = send_through_pause(steps, options.select_gap_ms);
    const double expected =
        frames_in(options.select_gap_ms, slowed ? SlowedSpeed : normal_speed()) + ran_on.value_or(0.0);
    m_pause.touched();
    if (!ran_on) {
        count_ran(expected);
        return fast::Ready::Never;
    }

    // root-cause: the game itself ignores some of these taps, most often right after a retreat or when it did not get
    // to draw a frame. Then nothing changes: no panel opens and a selected card stays selected. So look which it was,
    // and let the caller try again. A tap on a panel that is still opening could do something else.
    const auto result_of = [&](const Screen& s) {
        const bool shows =
            s.view.selected && (fast::shows_retreat_button(to_picture(s.image), to_pos(m_task.m_retreat_button_pos)) ||
                                skill_button_ready(s.image));
        return fast::tap_result(shows, s.taken_at - m_ran_until, options.resume_retry_ms);
    };
    const auto screen = wait_screen(
        [&](const Screen& s) {
            return s.view.icon == fast::PauseIcon::Paused && result_of(s) != fast::TapResult::NotYetKnown;
        },
        VerifyTimeoutMs);
    if (!screen) {
        count_ran(expected);
        return fast::Ready::Never;
    }
    count_by_bar(bar_before, screen->image, expected);
    if (result_of(*screen) == fast::TapResult::Worked) {
        m_panel = *screen;
        if (!slowed && m_task.m_use_game_clock) {
            // If the last pause tap was missed, the clock took the game to run on at normal speed, but the open panel
            // slowed it.
            const double ran_on_ms = *ran_on * 1000 / (fast::FramesPerSecond * normal_speed());
            m_task.m_game_clock.take_back(std::llround(ran_on_ms * (1 - SlowedSpeed / normal_speed())));
        }
        m_task.note_game_slowed(true);
        return fast::Ready::Yes;
    }
    LogInfo << __FUNCTION__ << "| the operator was not selected" << location << VAR(target.x) << VAR(target.y)
            << VAR(slowed);
    if (!screen->view.selected) {
        accept_clean(*screen);
    }
    else if (const auto cards = find_cards(screen->image)) {
        m_selected_card = fast::raised_card(m_cards, card_positions(*cards));
    }
    return fast::Ready::NotYet;
}

bool asst::FastBattleGame::press_operator_button(const Point& button, size_t index)
{
    const auto location = m_task.find_oper_location(m_task.get_combat_data().actions.at(index));
    if (!location || !m_panel) {
        LogError << __FUNCTION__ << "| no panel is open" << index;
        return false;
    }
    m_panel.reset();
    m_attempt = Attempt { .index = index, .location = *location };
    m_attempt->tapped = send_action(tap(button));
    note_input(index);
    const auto closed = wait_screen(
        [](const Screen& s) { return s.view.icon == fast::PauseIcon::Paused && !s.view.selected; },
        VerifyTimeoutMs);
    if (!closed) {
        LogWarn << __FUNCTION__ << "| the operator's panel is still open";
        return false;
    }
    accept_clean(*closed);
    return true;
}

bool asst::FastBattleGame::retreat(size_t index)
{
    const auto location = m_task.find_oper_location(m_task.get_combat_data().actions.at(index));
    if (!press_operator_button(m_task.m_retreat_button_pos, index)) {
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
        { "waited_frames", times.waited_frames },
        { "estimated_frames", times.estimated_frames },
    };
}
