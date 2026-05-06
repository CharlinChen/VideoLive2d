#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>
#include "chroma_player/playback_schedule.h"
#include <cmath>

using namespace chroma_player;

// --- Unit Tests ---

TEST(PlaybackSchedule, EvenlyDivisibleNosPingPong) {
    // 10s playback, 5s video = 2 complete loops, no ping-pong
    auto schedule = PlaybackScheduleCalculator::calculate(5.0, 10.0, 30.0);
    EXPECT_EQ(schedule.completeLoops, 2);
    EXPECT_FALSE(schedule.hasPingPong);
    EXPECT_DOUBLE_EQ(schedule.pingPongDuration, 0.0);
    EXPECT_DOUBLE_EQ(schedule.totalDuration, 10.0);
}

TEST(PlaybackSchedule, HasRemainderWithPingPong) {
    // 7s playback, 5s video: floor(7/5)=1 loop, remainder=2s ping-pong
    auto schedule = PlaybackScheduleCalculator::calculate(5.0, 7.0, 30.0);
    EXPECT_EQ(schedule.completeLoops, 1);
    EXPECT_TRUE(schedule.hasPingPong);
    EXPECT_NEAR(schedule.pingPongDuration, 2.0, 1e-9);
    EXPECT_DOUBLE_EQ(schedule.totalDuration, 7.0);
    // Forward 1s = 30 frames, reverse 1s = 30 frames
    EXPECT_EQ(schedule.pingPongForwardFrames, 30);
    EXPECT_EQ(schedule.pingPongReverseFrames, 30);
}

TEST(PlaybackSchedule, DurationLessThanVideo) {
    // 3s playback, 5s video: floor(3/5)=0 loops, remainder=3s ping-pong
    auto schedule = PlaybackScheduleCalculator::calculate(5.0, 3.0, 30.0);
    EXPECT_EQ(schedule.completeLoops, 0);
    EXPECT_TRUE(schedule.hasPingPong);
    EXPECT_NEAR(schedule.pingPongDuration, 3.0, 1e-9);
    EXPECT_DOUBLE_EQ(schedule.totalDuration, 3.0);
}

TEST(PlaybackSchedule, InvalidInputsReturnEmpty) {
    auto s1 = PlaybackScheduleCalculator::calculate(0.0, 10.0, 30.0);
    EXPECT_EQ(s1.totalDuration, 0.0);

    auto s2 = PlaybackScheduleCalculator::calculate(5.0, 0.0, 30.0);
    EXPECT_EQ(s2.totalDuration, 0.0);

    auto s3 = PlaybackScheduleCalculator::calculate(5.0, 10.0, 0.0);
    EXPECT_EQ(s3.totalDuration, 0.0);

    auto s4 = PlaybackScheduleCalculator::calculate(-1.0, 10.0, 30.0);
    EXPECT_EQ(s4.totalDuration, 0.0);
}

TEST(PlaybackSchedule, PingPongFrameSequenceStartsAndEndsAtZero) {
    // 2s ping-pong at 30fps: forward 30 frames, reverse 30 frames
    auto frames = PlaybackScheduleCalculator::generatePingPongFrameSequence(2.0, 30.0);
    ASSERT_FALSE(frames.empty());
    EXPECT_EQ(frames.front(), 0);
    EXPECT_EQ(frames.back(), 0);
}

TEST(PlaybackSchedule, PingPongFrameSequenceEmptyForZeroDuration) {
    auto frames = PlaybackScheduleCalculator::generatePingPongFrameSequence(0.0, 30.0);
    EXPECT_TRUE(frames.empty());
}

TEST(PlaybackSchedule, PingPongFrameSequenceMonotonicity) {
    auto frames = PlaybackScheduleCalculator::generatePingPongFrameSequence(2.0, 10.0);
    // Forward: 10 frames (0..10), Reverse: 10 frames (9..0)
    // Total sequence length = 11 + 10 = 21
    ASSERT_EQ(frames.size(), 21u);

    // First half should be non-decreasing
    for (size_t i = 1; i <= 10; ++i) {
        EXPECT_GE(frames[i], frames[i - 1]);
    }
    // Second half should be non-increasing
    for (size_t i = 12; i < frames.size(); ++i) {
        EXPECT_LE(frames[i], frames[i - 1]);
    }
}

// --- Property-Based Tests ---

// Feature: chroma-key-player, Property 3: Playback schedule total duration
// For any positive video duration V and positive playback duration D,
// the total playback time (complete loops * V + ping-pong duration) shall equal exactly D.
// Validates: Requirements 6.1, 6.2, 7.1
RC_GTEST_PROP(PlaybackSchedulePBT, TotalDurationEqualsRequested, ()) {
    // Generate positive durations: video 0.1-100s, playback 0.1-1000s, fps 1-120
    double videoDuration = *rc::gen::map(rc::gen::inRange(1, 10000), [](int v) {
        return v / 100.0;
    });
    double playbackDuration = *rc::gen::map(rc::gen::inRange(1, 100000), [](int v) {
        return v / 100.0;
    });
    double fps = *rc::gen::map(rc::gen::inRange(1, 120), [](int v) {
        return static_cast<double>(v);
    });

    auto schedule = PlaybackScheduleCalculator::calculate(videoDuration, playbackDuration, fps);

    // Total duration must equal requested playback duration
    RC_ASSERT(std::abs(schedule.totalDuration - playbackDuration) < 1e-9);

    // Verify: completeLoops * videoDuration + pingPongDuration == playbackDuration
    double computedTotal = schedule.completeLoops * videoDuration + schedule.pingPongDuration;
    RC_ASSERT(std::abs(computedTotal - playbackDuration) < 1e-6);
}

// Feature: chroma-key-player, Property 4: Ping-pong frame sequence returns to origin
// For any positive ping-pong duration P and frame rate FPS, the generated frame index
// sequence shall start at frame 0 and end at frame 0.
// Validates: Requirements 7.3, 7.4
RC_GTEST_PROP(PlaybackSchedulePBT, PingPongReturnsToOrigin, ()) {
    double pingPongDuration = *rc::gen::map(rc::gen::inRange(1, 10000), [](int v) {
        return v / 100.0;
    });
    double fps = *rc::gen::map(rc::gen::inRange(1, 120), [](int v) {
        return static_cast<double>(v);
    });

    auto frames = PlaybackScheduleCalculator::generatePingPongFrameSequence(pingPongDuration, fps);

    // Must not be empty for positive inputs
    RC_ASSERT(!frames.empty());
    // Must start at frame 0
    RC_ASSERT(frames.front() == 0);
    // Must end at frame 0
    RC_ASSERT(frames.back() == 0);
}

// Feature: chroma-key-player, Property 5: Playback schedule no ping-pong when evenly divisible
// For any positive video duration V and playback duration D where D mod V == 0,
// the playback schedule shall consist of exactly D/V complete loops with no ping-pong segment.
// Validates: Requirements 7.2
RC_GTEST_PROP(PlaybackSchedulePBT, NoPingPongWhenEvenlyDivisible, ()) {
    // Generate video duration and a multiplier to ensure exact divisibility
    double videoDuration = *rc::gen::map(rc::gen::inRange(1, 1000), [](int v) {
        return v / 10.0;
    });
    int multiplier = *rc::gen::inRange(1, 100);
    double playbackDuration = videoDuration * multiplier;
    double fps = *rc::gen::map(rc::gen::inRange(1, 120), [](int v) {
        return static_cast<double>(v);
    });

    auto schedule = PlaybackScheduleCalculator::calculate(videoDuration, playbackDuration, fps);

    RC_ASSERT(schedule.completeLoops == multiplier);
    RC_ASSERT(!schedule.hasPingPong);
    RC_ASSERT(std::abs(schedule.pingPongDuration) < 1e-9);
}
