#include "ControllerAPI.h"

#include "Utils/Logger.hpp"

namespace asst
{
bool ControllerAPI::run_touch_steps(const std::vector<fast::TouchStep>& steps)
{
    const InputEvent commit { .type = InputEvent::Type::COMMIT };
    const InputEvent lift { .type = InputEvent::Type::TOUCH_UP };
    bool finger_down = false;

    for (size_t index = 0; index < steps.size(); ++index) {
        const auto& step = steps[index];
        const char* type = "unknown";
        bool sent = false;
        switch (step.type) {
        case fast::TouchStep::Type::Down:
            type = "Down";
            finger_down = true;
            sent =
                inject_input_event({ .type = InputEvent::Type::TOUCH_DOWN, .point = Point(step.pos.x, step.pos.y) }) &&
                inject_input_event(commit);
            break;
        case fast::TouchStep::Type::Move:
            type = "Move";
            sent =
                inject_input_event({ .type = InputEvent::Type::TOUCH_MOVE, .point = Point(step.pos.x, step.pos.y) }) &&
                inject_input_event(commit);
            break;
        case fast::TouchStep::Type::Up:
            type = "Up";
            sent = inject_input_event(lift) && inject_input_event(commit);
            finger_down = !sent;
            break;
        case fast::TouchStep::Type::Wait:
            type = "Wait";
            sent = inject_input_event({ .type = InputEvent::Type::WAIT_MS, .milisec = step.ms });
            break;
        }
        if (!sent) {
            LogError << __FUNCTION__ << "touch step failed" << VAR(index) << VAR(type);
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
