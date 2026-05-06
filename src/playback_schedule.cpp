#include "chroma_player/playback_schedule.h"
#include <cmath>
#include <algorithm>

namespace chroma_player {

PlaybackSchedule PlaybackScheduleCalculator::calculate(
    double videoDuration, double playbackDuration, double fps) {
    PlaybackSchedule schedule;

    // Guard against invalid inputs
    if (videoDuration <= 0.0 || playbackDuration <= 0.0 || fps <= 0.0) {
        schedule.totalDuration = 0.0;
        return schedule;
    }

    schedule.totalDuration = playbackDuration;

    // Calculate how many complete loops fit and the remainder
    // Use round-then-check approach to handle floating-point imprecision
    double rawLoops = playbackDuration / videoDuration;
    int completeLoops = static_cast<int>(std::floor(rawLoops));
    double remainder = playbackDuration - (completeLoops * videoDuration);

    // Use a relative epsilon to handle floating-point imprecision
    // If remainder is very close to videoDuration, it means floor rounded down incorrectly
    const double epsilon = 1e-9 * std::max(1.0, std::max(playbackDuration, videoDuration));

    if (remainder > videoDuration - epsilon) {
        // Remainder is essentially a full video duration, so count it as another loop
        completeLoops += 1;
        remainder = 0.0;
    }

    if (remainder < epsilon) {
        // Evenly divisible: no ping-pong needed
        schedule.completeLoops = completeLoops;
        schedule.hasPingPong = false;
        schedule.pingPongDuration = 0.0;
        schedule.pingPongForwardFrames = 0;
        schedule.pingPongReverseFrames = 0;
    } else {
        // Has remainder: play complete loops then ping-pong for the remainder
        schedule.completeLoops = completeLoops;
        schedule.hasPingPong = true;
        schedule.pingPongDuration = remainder;

        // Forward half and reverse half of the ping-pong
        double forwardTime = remainder / 2.0;
        double reverseTime = remainder / 2.0;

        schedule.pingPongForwardFrames = static_cast<int64_t>(std::round(forwardTime * fps));
        schedule.pingPongReverseFrames = static_cast<int64_t>(std::round(reverseTime * fps));
    }

    return schedule;
}

std::vector<int64_t> PlaybackScheduleCalculator::generatePingPongFrameSequence(
    double pingPongDuration, double fps) {
    std::vector<int64_t> frames;

    if (pingPongDuration <= 0.0 || fps <= 0.0) {
        return frames;
    }

    double forwardTime = pingPongDuration / 2.0;
    double reverseTime = pingPongDuration / 2.0;

    int64_t forwardFrames = static_cast<int64_t>(std::round(forwardTime * fps));
    int64_t reverseFrames = static_cast<int64_t>(std::round(reverseTime * fps));

    // Forward phase: frame 0, 1, 2, ..., forwardFrames
    for (int64_t i = 0; i <= forwardFrames; ++i) {
        frames.push_back(i);
    }

    // Reverse phase: from (forwardFrames - 1) back down to 0
    for (int64_t i = forwardFrames - 1; i >= 0; --i) {
        frames.push_back(i);
    }

    return frames;
}

} // namespace chroma_player
