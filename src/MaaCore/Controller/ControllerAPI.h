#pragma once

#include <string>
#include <vector>

#include "Common/AsstTypes.h"
#include "FastBattle/TouchSteps.h"
#include "MaaUtils/NoWarningCVMat.hpp"

namespace asst
{
struct InputEvent;

enum class ControllerType
{
    Adb,
    Minitouch,
    Maatouch,
    MacPlayTools,
#ifdef _WIN32
    Win32,
#endif
    MaaFwAdb,
    ModAvd,
#if ASST_WITH_EMULATOR_EXTRAS
    Mumu,
#endif
#ifdef __ANDROID__
    MaaFwAndroidNative,
#endif
};

class ControllerAPI
{
public:
    // 全控制器共享的触控节奏基准，对齐 minitouch 行为：minitouch 用协议内建的 w 2 等待为
    // 每个插值步进定拍，无此协议的本地输入后端按同样的 2ms 步进间隔执行；每次 touch
    // down/up 各保持 50ms（w 50），使目标识别为完整手势
    static constexpr int SwipeIntervalMs = 2;
    static constexpr int TouchHoldMs = 50;

    virtual ~ControllerAPI() = default;

    virtual bool connect(const std::string& adb_path, const std::string& address, const std::string& config) = 0;
    virtual bool inited() const noexcept = 0;

    virtual void set_swipe_with_pause([[maybe_unused]] bool enable) noexcept {}

    virtual void set_kill_adb_on_exit([[maybe_unused]] bool enable) noexcept {}

    virtual const std::string& get_uuid() const = 0;

    virtual size_t get_pipe_data_size() const noexcept = 0;

    virtual size_t get_version() const noexcept = 0;

    virtual bool screencap(cv::Mat& image_payload, bool allow_reconnect = false) = 0;

    // 预览只需要画面，不需要识别前的输入操作；无此区别的控制器沿用普通截图。
    virtual bool screencap_for_preview(cv::Mat& image_payload, bool allow_reconnect = false)
    {
        return screencap(image_payload, allow_reconnect);
    }

    virtual bool start_game(const std::string& client_type) = 0;
    virtual bool stop_game(const std::string& client_type) = 0;

    virtual bool click(const Point& p) = 0;

    virtual bool input(const std::string& text) = 0;

    virtual bool swipe(
        const Point& p1,
        const Point& p2,
        int duration = 0,
        SwipeExtraDirection extra_swipe = SwipeExtraDirection::None,
        double slope_in = 1,
        double slope_out = 1,
        bool with_pause = false) = 0;
    // TODO: 抽象出gesture类

    virtual bool inject_input_event(const InputEvent& event) = 0;

    // Runs a timed touch sequence and returns once it is over. The default sends it event by event,
    // so it needs inject_input_event, and needs WAIT_MS to block; a backend that queues waits overrides this.
    virtual bool run_touch_steps(const std::vector<fast::TouchStep>& steps);

    virtual bool press_esc() = 0;
    virtual ControlFeat::Feat support_features() const noexcept = 0;

    virtual std::pair<int, int> get_screen_res() const noexcept = 0;

    ControllerAPI& operator=(const ControllerAPI&) = delete;
    ControllerAPI& operator=(ControllerAPI&&) = delete;

    virtual void back_to_home() noexcept {}

    virtual void set_main_screen_recognition(bool /*on*/) {}
};

struct InputEvent
{
    enum class Type
    {
        TOUCH_DOWN,
        TOUCH_UP,
        TOUCH_MOVE,
        TOUCH_RESET,
        KEY_DOWN,
        KEY_UP,
        WAIT_MS,
        COMMIT,
        UNKNOWN = INT_MAX
    } type = Type::UNKNOWN;

    int pointerId = 0;
    asst::Point point = { 0, 0 };
    int keycode = 0;
    long milisec = 0;
};

inline bool ControllerAPI::run_touch_steps(const std::vector<fast::TouchStep>& steps)
{
    const InputEvent commit { .type = InputEvent::Type::COMMIT };
    const InputEvent lift { .type = InputEvent::Type::TOUCH_UP };
    bool finger_down = false;

    for (const auto& step : steps) {
        bool sent = false;
        switch (step.type) {
        case fast::TouchStep::Type::Down:
            finger_down = true;
            sent =
                inject_input_event({ .type = InputEvent::Type::TOUCH_DOWN, .point = Point(step.pos.x, step.pos.y) }) &&
                inject_input_event(commit);
            break;
        case fast::TouchStep::Type::Up:
            sent = inject_input_event(lift) && inject_input_event(commit);
            finger_down = !sent;
            break;
        case fast::TouchStep::Type::Wait:
            sent = inject_input_event({ .type = InputEvent::Type::WAIT_MS, .milisec = step.ms });
            break;
        }
        if (!sent) {
            // As in swipe: a finger left on the screen would break every later input.
            if (finger_down && inject_input_event(lift)) {
                inject_input_event(commit);
            }
            return false;
        }
    }
    return true;
}
} // namespace asst
