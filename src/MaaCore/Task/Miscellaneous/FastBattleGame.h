#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include <meojson/json.hpp>

#include "Common/AsstBattleDef.h"
#include "Common/AsstTypes.h"
#include "FastBattle/ChainRunner.h"
#include "FastBattle/PauseControl.h"
#include "FastBattle/ScreenCheck.h"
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

    // Resumes the game if this chain may have left it paused and the battle is still on. Never throws.
    void leave_running() noexcept;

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

    // IPauseScreen
    virtual std::optional<fast::PauseIcon> look() override;
    virtual bool tap_pause() override;
    virtual int64_t now_ms() override;

    std::optional<Screen> take_screen();
    // A screen for which wanted holds once the camera rests, or nullopt after timeout_ms.
    std::optional<Screen> wait_screen(const std::function<bool(const Screen&)>& wanted, int timeout_ms);

    bool confirm_paused();
    // Closes the direction wheel and deselects cards and operators. On success m_clean holds the screen.
    bool clear_selection();
    void clear_selection_unseen();

    static std::vector<battle::DeploymentOper> find_cards(const cv::Mat& image);
    // Updates the cards. False if one of them is unknown.
    bool read_hotbar(const cv::Mat& image);
    std::vector<battle::DeploymentOper>::const_iterator find_card(const battle::OperNameTag& name) const;
    bool select_card();
    bool select_operator(const Point& location, Report& report);
    bool press_operator_button(const Point& button, Report& report);

    bool deploy(const battle::copilot::Action& action, Report& report);
    bool use_skill(const battle::copilot::Action& action, Report& report);
    bool retreat(const battle::copilot::Action& action, Report& report);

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
    bool m_may_be_paused = false;
    bool m_resuming = false; // clean up even after Stop
    bool m_blind = false;    // the last screenshot failed

    cv::Mat m_clean;
    std::vector<fast::Pos> m_cards;           // every card, as last seen with nothing selected
    std::optional<fast::Pos> m_usable_card;   // one that can be selected
    std::optional<fast::Pos> m_selected_card; // the last card tapped or dragged, while it may be selected
    bool m_operator_selected = false;
};
} // namespace asst
