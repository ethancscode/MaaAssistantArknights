#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include <meojson/json.hpp>

#include "Common/AsstBattleDef.h"
#include "Common/AsstTypes.h"
#include "FastBattle/ActionCheck.h"
#include "FastBattle/ChainRunner.h"
#include "FastBattle/PauseControl.h"
#include "FastBattle/ScreenCheck.h"
#include "FastBattle/ScreenWait.h"
#include "FastBattle/TouchSteps.h"
#include "MaaUtils/NoWarningCVMat.hpp"

namespace asst
{
class BattleProcessTask;

// One chain of a fast_input strategy in the real game. The caller must call leave_running() on every exit.
class FastBattleGame final : public fast::IChainGame, private fast::IPauseScreen
{
public:
    // Times in the reports count from started_at. The chain's trigger is taken to be now.
    FastBattleGame(BattleProcessTask& task, fast::ChainRange range, int64_t started_at);
    virtual ~FastBattleGame() override = default;

    virtual bool pause() override;
    virtual bool resume() override;
    virtual bool step(int frames) override;
    virtual bool matches(const fast::UntilSpec& until) override;
    virtual bool can_run(size_t index) override;
    virtual bool run_paused(size_t index) override;
    virtual bool run_normal(size_t index) override;
    virtual bool in_battle() override;
    virtual bool stop_requested() override;
    virtual bool lost_control() override;
    virtual void give_up() override;

    // Resumes the game if this chain may have left it paused and the battle is still on. Returns once it is seen
    // running, the battle is over, Stop is pressed or control is lost. Never throws.
    void leave_running() noexcept;

    // Resumes the game if it is paused and a battle is on, whoever paused it. Never throws.
    static void ensure_running(BattleProcessTask& task) noexcept;

    json::object timing(size_t index, fast::ActionOutcome outcome) const;

private:
    struct Screen
    {
        cv::Mat image;
        fast::PauseIcon icon = fast::PauseIcon::Hidden;
        bool selected = false; // a card or an operator
        bool wheel = false;    // the direction wheel shows
    };

    struct Report
    {
        int64_t input_at = -1;
        int64_t resumed_at = -1;
        int game_ms = -1;
        bool slowed = false;
    };

    // The last action done in the pause, for the case that its success was not seen.
    struct Attempt
    {
        size_t index = 0;
        Point location;
        std::optional<battle::DeploymentOper> oper; // Deploy: the card
        size_t cards_before = 0;
        bool tapped = false;                        // Skill and Retreat: the button
        fast::PanelEnd panel = fast::PanelEnd::NotSeen;
    };

    // IPauseScreen
    virtual std::optional<fast::PauseIcon> look() override;
    virtual bool tap_pause() override;
    virtual int64_t now_ms() override;

    // Takes a new screenshot. Reconnects if need be, which can take a minute.
    bool refresh_image();
    std::optional<Screen> take_screen();
    // A screen for which wanted holds once the camera rests, or nullopt if it does not come in time.
    std::optional<Screen> wait_screen(const std::function<bool(const Screen&)>& wanted, int timeout_ms);

    bool confirm_paused();
    // Closes the direction wheel and deselects cards and operators. m_clean then holds the screen, or is empty if
    // it failed.
    bool clear_selection();

    // nullopt if the hotbar could not be read.
    static std::optional<std::vector<battle::DeploymentOper>> find_cards(const cv::Mat& image);
    fast::CardState card_state(const cv::Mat& image, const Attempt& attempt) const;
    // Updates the cards. False if it failed or one of them is unknown.
    bool read_hotbar(const cv::Mat& image);
    std::vector<battle::DeploymentOper>::const_iterator find_card(const battle::OperNameTag& name) const;
    bool select_card();
    bool select_operator(const Point& location, Report& report);
    bool press_operator_button(const Point& button, size_t index, const Point& location, Report& report);

    bool deploy(size_t index, Report& report);
    bool use_skill(size_t index, Report& report);
    bool retreat(size_t index, Report& report);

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
    // Sends a sequence that lets the game run for gap_ms and pauses it again.
    bool send_through_pause(const std::vector<fast::TouchStep>& steps, int gap_ms);
    std::vector<fast::TouchStep> tap(const Point& at) const;
    void note_input(Report& report);

    BattleProcessTask& m_task;
    fast::ChainRange m_range;
    int64_t m_started_at = 0;
    int64_t m_triggered_at = 0;
    std::vector<Report> m_reports;

    fast::PauseControl m_pause;
    fast::Pos m_pause_button;
    int64_t m_last_look_at = 0;
    int64_t m_reconnect_ms = 0;   // of the last wait's look
    bool m_may_be_paused = false;
    bool m_resuming = false;      // clean up even after Stop
    bool m_ordinary_code = false; // code that presses pause without telling m_pause may have run
    std::optional<Attempt> m_attempt;

    cv::Mat m_clean;
    std::vector<fast::Pos> m_cards;           // every card, as last seen with nothing selected
    std::optional<fast::Pos> m_usable_card;   // one that can be selected
    std::optional<fast::Pos> m_selected_card; // the card selected by select_card()
};
} // namespace asst
