#pragma once

#include <cstdint>
#include <vector>

namespace chroma_player {

struct PlaybackSchedule {
    int completeLoops = 0;          // Number of complete video loops
    double pingPongDuration = 0.0;  // Duration of ping-pong segment (0 if none)
    double totalDuration = 0.0;     // Total playback duration (should equal requested)
    bool hasPingPong = false;       // Whether ping-pong is needed

    // Ping-pong frame sequence details
    int64_t pingPongForwardFrames = 0;  // Frames in forward phase
    int64_t pingPongReverseFrames = 0;  // Frames in reverse phase
};

class PlaybackScheduleCalculator {
public:
    // Calculate playback schedule given video duration, playback duration, and fps
    static PlaybackSchedule calculate(double videoDuration, double playbackDuration, double fps);

    // Generate frame index sequence for ping-pong segment
    static std::vector<int64_t> generatePingPongFrameSequence(
        double pingPongDuration, double fps);
};

} // namespace chroma_player
