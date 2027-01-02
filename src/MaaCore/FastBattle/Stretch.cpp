#include "Stretch.h"

#include <algorithm>
#include <charconv>

namespace asst::fast
{
// From the end of a stretch to the panel being open again: 3 frames for each try to select the operator.
static constexpr int SwitchFrames = 10;
// With less than this left, frame by frame at once.
static constexpr int WorthFrames = 3 * FramesPerSecond;
static constexpr int ShortestStretch = FramesPerSecond / 2;

static std::optional<int> parse_number(std::string_view text)
{
    int number = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc {} && end == text.data() + text.size() ? std::make_optional(number) : std::nullopt;
}

std::optional<SkillPoints> parse_skill_points(std::string_view text)
{
    const size_t slash = text.find('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    const auto have = parse_number(text.substr(0, slash));
    const auto need = parse_number(text.substr(slash + 1));
    if (!have || !need || *have < 0 || *need < 1 || *have > *need) {
        return std::nullopt;
    }
    return SkillPoints { *have, *need };
}

void WaitEstimate::read(int missing, double at_frames)
{
    // Over a shorter time, whole numbers say too little about the rate.
    static constexpr int MeasureFrames = 2 * FramesPerSecond;

    const Reading now { missing, at_frames };
    if (!m_last || missing > m_last->missing) {
        m_measured_from = now;
        m_rate = 1.0;
        m_rate_known = false;
    }
    else if (at_frames - m_measured_from->at >= MeasureFrames) {
        // Up to one more than the whole numbers show.
        const int gained = m_measured_from->missing - missing + 1;
        m_rate = std::max(1.0, gained * FramesPerSecond / (at_frames - m_measured_from->at));
        m_rate_known = true;
        m_measured_from = now;
    }
    m_last = now;
}

double WaitEstimate::frames_left() const
{
    // The number is whole, so up to one less can be missing.
    return m_last ? std::max(0, m_last->missing - 1) * FramesPerSecond / m_rate : 0.0;
}

int stretch_frames(double frames_left, bool sure)
{
    if (frames_left < WorthFrames) {
        return 0;
    }
    const double most = frames_left - ExactWaitFrames - SwitchFrames;
    const int frames = static_cast<int>(sure ? most : most / 2);
    return frames >= ShortestStretch ? frames : 0;
}

bool select_is_urgent(const SelectReason& reason)
{
    // While an operator lands, a bright light lies where the map shows that the skill is ready.
    static constexpr int LandingFrames = FramesPerSecond;

    return reason.retreat || reason.skill_shows_ready ||
           (reason.since_deployed && *reason.since_deployed < LandingFrames);
}

StretchEnd watch_stretch(IRunningGame& game, int64_t until_ms)
{
    int64_t longest_look = 150; // ms, about what one takes
    while (true) {
        if (game.stop_requested()) {
            return StretchEnd::Cut;
        }
        const int64_t start = game.now_ms();
        if (start + 2 * longest_look > until_ms) {
            return StretchEnd::Over;
        }
        if (!game.look() || !game.in_battle() || game.lost_control() || game.stop_requested()) {
            return StretchEnd::Cut;
        }
        if (game.reason_shows()) {
            return StretchEnd::ReasonShows;
        }
        longest_look = std::max(longest_look, game.now_ms() - start);
    }
}
} // namespace asst::fast
