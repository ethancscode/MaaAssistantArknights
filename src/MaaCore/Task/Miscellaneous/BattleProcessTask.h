#pragma once
#include <functional>

#include "Task/AbstractTask.h"
#include "Task/BattleHelper.h"

#include "Common/AsstBattleDef.h"
#include "Common/AsstTypes.h"
#include "Config/Miscellaneous/TilePack.h"
#include "FastBattle/ChainRunner.h"

namespace asst
{
class FastBattleGame;

class BattleProcessTask : public AbstractTask, public BattleHelper
{
public:
    friend class FastBattleGame;

    BattleProcessTask(const AsstCallback& callback, Assistant* inst, std::string_view task_chain);
    virtual ~BattleProcessTask() override = default;

    virtual bool set_stage_name(const std::string& stage_name) override;

    void set_wait_until_end(bool wait_until_end) { m_need_to_wait_until_end = wait_until_end; };

    void set_formation_task_ptr(std::shared_ptr<std::unordered_map<battle::OperNameTag, std::string>> value);

protected:
    virtual bool _run() override;

    virtual AbstractTask& this_task() override { return *this; }

    virtual void clear() override;

    virtual bool
        do_derived_action([[maybe_unused]] const battle::copilot::Action& action, [[maybe_unused]] size_t index)
    {
        return false;
    }

    virtual battle::copilot::CombatData& get_combat_data() { return m_combat_data; }

    virtual bool need_to_wait_until_end() const { return m_need_to_wait_until_end; }

    // 等待战斗结束期间是否继续策略轮询：经 set_wait_until_end 打开的等待是流程同步语义
    // （等战斗结束再导航下一关），不应隐式挂机；依赖等待期轮询驱动战斗的模式由其 override 打开
    virtual bool need_strategy_during_wait() const noexcept { return false; }

    bool to_group();
    bool do_action(const battle::copilot::Action& action, size_t index);
    // wait is what waits for the action's conditions. If it returns false, the action is not done.
    // timing is added to the action's report.
    bool do_action(
        const battle::copilot::Action& action,
        size_t index,
        const std::function<bool()>& wait,
        const json::object& timing = json::object());
    // The action itself, without its conditions and delays.
    bool perform_action(const battle::copilot::Action& action, size_t index);

    // For strategies with fast_input: runs every chain in one pause.
    void run_fast_actions(FastBattleGame& game);
    void run_fast_chain(FastBattleGame& game, fast::ChainRange range, const std::vector<fast::FastFields>& fields);
    // Waits until the skill is ready or its timeout is over. Returns when the screenshot that ended the wait was taken,
    // or nullopt if the battle ended or Stop was pressed. Does not wait, and returns the time of the call, in bullet
    // time and if the operator is not on the field.
    std::optional<int64_t> wait_skill_ready(const battle::copilot::Action& action);
    std::optional<Point> find_oper_location(const battle::copilot::Action& action);

    // 将作业步骤中的name转换为具体干员名
    battle::OperNameTag get_name_from_group(battle::Role role, const std::string& oper_name_in_action);
    void notify_action(const battle::copilot::Action& action, const json::object& timing = json::object());
    bool wait_condition(const battle::copilot::Action& action);
    // Waits for enough DP and for the redeployment time. image may be empty.
    bool wait_deployable(const battle::copilot::Action& action, cv::Mat image);
    bool enter_bullet_time(battle::Role role, const std::string& name, const std::optional<Point>& location);
    void sleep_and_do_strategy(unsigned millisecond);

    battle::copilot::CombatData m_combat_data;
    std::unordered_map</*group*/ battle::OperNameTag, /*oper*/ battle::OperNameTag> m_oper_in_group;

    bool m_in_bullet_time = false;
    bool m_need_to_wait_until_end = false;
    std::shared_ptr<std::unordered_map<battle::OperNameTag, std::string>> m_formation_ptr = nullptr;
};
}
