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
// While an operator lands, a bright light lies where the map shows that the skill is ready.
static constexpr int LandingFrames = FramesPerSecond;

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
    const bool follows = m_last && missing <= m_last->missing;
    const double passed = follows ? at_frames - m_last->at : 0.0;
    m_has_second = follows && passed >= FramesPerSecond;
    // Over a longer time it counts as the rate.
    m_jumped = follows && passed < MeasureFrames && m_last->missing - missing > m_rate * passed / FramesPerSecond + 1;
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

std::optional<int> ConfirmedReading::read(std::optional<int> number)
{
    if (number && number == m_first) {
        m_first.reset();
        return number;
    }
    m_first = number;
    return std::nullopt;
}

bool points_are_steady(const WaitEstimate& estimate, std::optional<double> since_deployed)
{
    if (since_deployed && *since_deployed < LandingFrames) {
        return false;
    }
    // Shortly after the landing, one reading does not show whether points are still arriving.
    const bool just_landed = since_deployed && *since_deployed < 2 * LandingFrames;
    return !estimate.jumped() && (!just_landed || estimate.has_second_reading());
}

bool can_run_to_expected(double frames_left, std::optional<double> since_deployed)
{
    const double landing = since_deployed ? std::max(0.0, LandingFrames - *since_deployed) : 0.0;
    return landing == 0.0 || frames_left >= landing + WorthFrames;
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

int timed_frames(double frames_left, int margin)
{
    const double frames = frames_left - margin;
    if (frames < ShortestTimedPart) {
        return 0;
    }
    return static_cast<int>(std::min<double>(frames, LongestTimedPart));
}

bool select_is_urgent(const SelectReason& reason)
{
    return reason.retreat || reason.skill_shows_ready || reason.after_timed ||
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
