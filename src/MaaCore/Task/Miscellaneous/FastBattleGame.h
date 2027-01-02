#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

#include <meojson/json.hpp>

#include "Common/AsstBattleDef.h"
#include "Common/AsstTypes.h"
#include "FastBattle/ActionCheck.h"
#include "FastBattle/ChainRunner.h"
#include "FastBattle/ChainTimes.h"
#include "FastBattle/PauseControl.h"
#include "FastBattle/ScreenCheck.h"
#include "FastBattle/ScreenWait.h"
#include "FastBattle/StepView.h"
#include "FastBattle/Stretch.h"
#include "FastBattle/TouchSteps.h"
#include "MaaUtils/NoWarningCVMat.hpp"

namespace asst
{
class BattleProcessTask;

// The real game during a fast_input strategy. Its destructor is the only guard on every way out: unless the battle is
// over, it leaves the game running with nothing selected, whether a chain or ordinary code left it otherwise.
class FastBattleGame final : public fast::IChainGame, private fast::IPauseScreen, private fast::ICardScreen
{
public:
    explicit FastBattleGame(BattleProcessTask& task);
    virtual ~FastBattleGame() override;
    FastBattleGame(const FastBattleGame&) = delete;
    FastBattleGame& operator=(const FastBattleGame&) = delete;

    // Times in the reports count from here.
    void start_timing() { m_started_at = now_ms(); }

    // The next action could start from then on. For the first action of a chain, call it before begin_chain().
    void note_trigger(int64_t at) { m_times.triggered(at); }

    // Call before run_chain().
    void begin_chain(fast::ChainRange range);

    // Call after ordinary code, which can leave a card selected or, if Stop or a misread screenshot ends it, the game
    // paused.
    void ordinary_code_ran();

    // Runs an ordinary wait, again if a misread screenshot cut it short. False if it failed or no more actions can run.
    bool wait_normal(const std::function<bool()>& wait);

    virtual bool pause() override;
    virtual bool resume() override;
    virtual bool step(int frames) override;
    virtual bool matches(const fast::UntilSpec& until) override;
    virtual fast::Ready can_run(size_t index, int waited) override;
    virtual bool wait_step(int frames) override;
    virtual int frames_to_spare(size_t index, int waited) override;
    virtual bool run_on(size_t index, int frames) override;
    virtual void remember_dp() override;
    virtual bool run_paused(size_t index) override;
    virtual bool run_normal(size_t index) override;
    virtual bool in_battle() override;
    virtual bool stop_requested() override;
    virtual bool lost_control() override;

    // For the report of a chain's action, once the chain is over.
    json::object timing(size_t index, fast::ActionOutcome outcome) const;
    // For the report of an ordinary action, which is sent when MAA turns to it, before it waits for anything.
    json::object start_time() const;

private:
    struct Screen
    {
        cv::Mat image;
        fast::PauseView view;
        int64_t taken_at = 0;
        int64_t shown_since = 0; // wait_screen(): when the first screenshot was taken that showed what it waited for
    };

    // The last action done in the pause, for the case that its success was not seen.
    struct Attempt
    {
        size_t index = 0;
        Point location;
        std::optional<battle::DeploymentOper> oper; // Deploy: the card
        size_t cards_before = 0;
        cv::Mat before;                             // Deploy: the screen with nothing selected
        bool tapped = false;                        // Skill and Retreat: the button
        fast::PanelEnd panel = fast::PanelEnd::NotSeen;
    };

    // IPauseScreen
    virtual std::optional<fast::PauseView> look() override;
    virtual void keep() override;
    virtual bool still() override;
    virtual bool tap_pause() override;
    virtual void undo() override;
    virtual void cleared() override;
    virtual bool connection_lost() override;
    virtual int64_t now_ms() override;

    // ICardScreen
    virtual bool card_selected() const override;
    virtual bool card_usable() const override;
    virtual bool read_cards() override;
    virtual bool select_card() override;

    // Takes a new screenshot. Reconnects if need be, which can take a minute.
    bool refresh_image();
    std::optional<Screen> take_screen();
    // A screen for which wanted holds once the camera rests, or nullopt if it does not come in time.
    std::optional<Screen> wait_screen(const std::function<bool(const Screen&)>& wanted, int timeout_ms);

    // Pauses the game if it is not. Returns how many frames ran since m_running_since if that took a tap, which the
    // caller has to count, or nullopt if it did not pause.
    std::optional<double> confirm_paused();
    // Closes the direction wheel and deselects cards and operators. m_clean then holds the screen, or is empty if
    // it failed.
    bool clear_selection();
    // The same, but does nothing if m_clean still shows the game.
    bool clean_screen();
    // This screen rests, with nothing selected.
    void accept_clean(const Screen& screen);

    // nullopt if the hotbar could not be read.
    static std::optional<std::vector<battle::DeploymentOper>> find_cards(const cv::Mat& image);
    // Names the cards whose operators are known.
    void name_cards(std::vector<battle::DeploymentOper>& cards) const;
    fast::CardState card_state(const cv::Mat& image, const Attempt& attempt) const;
    // The same, and looks at the DP if the cards do not tell.
    fast::CardState card_after_drag(const cv::Mat& image, const Attempt& attempt);
    std::optional<int> read_dp(const cv::Mat& image);
    // Keeps the DP bar of this screen, which rests in the pause.
    void note_bar(const Screen& screen);
    // Updates the cards. False if there are none to be seen.
    bool read_hotbar(const cv::Mat& image);
    std::vector<battle::DeploymentOper>::const_iterator find_card(const battle::OperNameTag& name) const;
    bool skill_button_ready(const cv::Mat& image) const;
    // Lets the paused game run for that long.
    bool run_frames(int frames, bool slowed);

    // Whether this action's wait runs in timed parts.
    bool waits_timed(const battle::copilot::Action& action) const;
    // Lets the paused game run for that long at normal speed, in one touch command, and ends with nothing selected.
    bool run_timed(int frames);

    // 1 or 2, with nothing selected.
    double normal_speed() const;
    // Every game frame that passes in a chain is counted by one of these.
    void count_stepped(int frames);
    void count_ran(double frames);
    // Counts what passed between bar_before and m_bar_frame, or expected if the bar does not tell. image is the screen
    // m_bar_frame was read from.
    void count_by_bar(std::optional<int> bar_before, const cv::Mat& image, double expected);
    // The action was done, or given up. The next one's frames count from now on.
    void note_finished(const battle::copilot::Action& action, bool done);

    fast::Ready can_deploy(const battle::copilot::Action& action, int waited);
    fast::Ready can_press(const battle::copilot::Action& action, size_t index, int waited);
    // Yes if the operator's panel is open now, NotYet if the game ignored the tap, Never if it cannot be tapped.
    // urgent selects a card first if possible, so that fewer frames pass.
    fast::Ready open_panel(const Point& location, size_t index, bool urgent);
    // Whether this screen, with nothing selected, shows that the action can be done.
    bool reason_shows(const battle::copilot::Action& action, const cv::Mat& image);
    // How many skill points or how much DP the action still needs, as the screen shows it now.
    std::optional<int> missing_points(const battle::copilot::Action& action);
    // Game frames since the operator on this tile was deployed, if that is known.
    std::optional<double> since_deployed(const Point& location) const;
    std::optional<fast::SkillPoints> read_skill_points(const cv::Mat& image) const;
    std::optional<int> read_cost(const battle::DeploymentOper& card, const cv::Mat& image) const;
    // Whether the DP has changed as the action asks for.
    bool dp_has_changed(const battle::copilot::Action& action, const cv::Mat& image);
    // The ordinary way to wait for the same. False if the battle ended or Stop was pressed.
    bool wait_dp_changed(const battle::copilot::Action& action);

    bool deploy(size_t index);
    bool press_operator_button(const Point& button, size_t index);
    bool retreat(size_t index);

    enum class Earlier
    {
        NotDone,
        Done,
        CannotTell,
    };

    // Whether run_paused() did this action after all. Records it if so.
    Earlier check_attempt(size_t index);
    fast::CardState find_card_running(const Attempt& attempt);

    bool send(const std::vector<fast::TouchStep>& steps);
    // For touches that can select something or open the wheel.
    bool send_action(const std::vector<fast::TouchStep>& steps);
    // Sends a sequence that lets the game run for gap_ms and pauses it again. The caller counts the frames of the gap,
    // and the result: those that ran after it because the last tap was missed. nullopt if it failed.
    std::optional<double> send_through_pause(const std::vector<fast::TouchStep>& steps, int gap_ms);
    std::vector<fast::TouchStep> tap(const Point& at) const;
    void note_input(size_t index);
    int since_start(int64_t at) const;

    BattleProcessTask& m_task;
    int64_t m_started_at = 0;
    fast::ChainTimes m_times;
    int64_t m_ran_until = 0;                         // the release of the last touch that paused the game
    std::optional<int64_t> m_running_since;          // while it runs, or may run, between two pauses
    double m_frames = 0.0;                           // all that were counted
    std::unordered_map<Point, double> m_deployed_at; // m_frames then

    fast::PauseControl m_pause;
    fast::Pos m_pause_button;
    int64_t m_last_look_at = 0;
    int64_t m_reconnect_ms = 0;     // of the last wait's look
    bool m_connection_lost = false; // reconnecting failed
    bool m_does_not_resume = false;
    std::optional<Attempt> m_attempt;
    std::optional<int> m_dp_before; // after the action before this one
    bool m_reason_missing = false;  // a look showed that the action had to wait
    bool m_watch_panel = false;     // in a long wait, once the map showed the reason
    bool m_select_missed = false;   // the last try to open a panel
    int m_missed_selects = 0;       // in a row, for this action
    int m_until_looks = 0;          // by matches() for the current until
    int m_stepped = 0;              // by wait_step() for this action, since the game last ran at normal speed
    int m_read_points_at = 0;       // m_stepped when the missing points are to be read next
    bool m_urgent = false;          // how to select this action's operator
    bool m_after_timed = false;     // a timed part has run for this action
    bool m_timed_ended = false;     // and can_run() has not looked since
    fast::WaitEstimate m_estimate;  // for this action
    fast::ConfirmedReading m_shown; // for m_estimate

    Screen m_seen;                  // the last look of m_pause
    cv::Mat m_kept;                 // an earlier one, to compare
    cv::Mat m_clean;                // the last with nothing selected; empty if what is selected is not known
    int64_t m_clean_at = 0;         // when it was taken
    bool m_at_rest = false;         // m_clean still shows the game: nothing was touched since
    std::optional<int> m_bar_frame; // the DP bar now, in the pause; empty if no screen since the last frame showed it
    std::optional<Screen> m_panel;  // the last screen with the panel of this action's operator open, if it still is
    std::vector<fast::Pos> m_cards; // every card, as last seen with nothing selected
    std::vector<battle::DeploymentOper> m_strangers; // the cards among them whose operator is not known
    std::optional<fast::Pos> m_usable_card;          // the one to tap to slow the game, if there is any
    std::optional<fast::Pos> m_selected_card;        // the card selected by select_card()
};
} // namespace asst
