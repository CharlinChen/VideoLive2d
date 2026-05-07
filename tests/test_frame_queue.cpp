#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>
#include <thread>
#include <vector>
#include "chroma_player/frame_queue.h"

using namespace chroma_player;

// Helper to create a test frame with given index
static DecodedFrame makeFrame(int64_t index, int width = 4, int height = 4) {
    DecodedFrame f;
    f.width = width;
    f.height = height;
    f.frameIndex = index;
    f.data.resize(width * height * 4, static_cast<uint8_t>(index & 0xFF));
    return f;
}

// --- Unit Tests ---

TEST(FrameQueueTest, InitiallyEmpty) {
    FrameQueue q(5);
    EXPECT_TRUE(q.empty());
    EXPECT_FALSE(q.full());
    EXPECT_EQ(q.size(), 0);
    EXPECT_EQ(q.capacity(), 5);
}

TEST(FrameQueueTest, PushPopOrdering) {
    FrameQueue q(5);

    EXPECT_TRUE(q.push(makeFrame(1)));
    EXPECT_TRUE(q.push(makeFrame(2)));
    EXPECT_TRUE(q.push(makeFrame(3)));

    EXPECT_EQ(q.size(), 3);

    DecodedFrame out;
    EXPECT_TRUE(q.pop(out));
    EXPECT_EQ(out.frameIndex, 1);
    EXPECT_TRUE(q.pop(out));
    EXPECT_EQ(out.frameIndex, 2);
    EXPECT_TRUE(q.pop(out));
    EXPECT_EQ(out.frameIndex, 3);

    EXPECT_TRUE(q.empty());
}

TEST(FrameQueueTest, PopFromEmptyReturnsFalse) {
    FrameQueue q(3);
    DecodedFrame out;
    EXPECT_FALSE(q.pop(out));
}

TEST(FrameQueueTest, FullBehavior) {
    FrameQueue q(3);
    EXPECT_TRUE(q.push(makeFrame(1)));
    EXPECT_TRUE(q.push(makeFrame(2)));
    EXPECT_TRUE(q.push(makeFrame(3)));
    EXPECT_TRUE(q.full());
    EXPECT_EQ(q.size(), 3);

    // Push with short timeout should fail when full
    EXPECT_FALSE(q.push(makeFrame(4), 10));
}

TEST(FrameQueueTest, ClearResetsQueue) {
    FrameQueue q(5);
    q.push(makeFrame(1));
    q.push(makeFrame(2));
    EXPECT_EQ(q.size(), 2);

    q.clear();
    EXPECT_TRUE(q.empty());
    EXPECT_EQ(q.size(), 0);

    // Can push again after clear
    EXPECT_TRUE(q.push(makeFrame(10)));
    DecodedFrame out;
    EXPECT_TRUE(q.pop(out));
    EXPECT_EQ(out.frameIndex, 10);
}

TEST(FrameQueueTest, ShutdownRejectsPush) {
    FrameQueue q(5);
    q.push(makeFrame(1));
    q.shutdown();

    EXPECT_TRUE(q.isShutdown());
    EXPECT_FALSE(q.push(makeFrame(2)));

    // Can still pop existing frames
    DecodedFrame out;
    EXPECT_TRUE(q.pop(out));
    EXPECT_EQ(out.frameIndex, 1);
}

TEST(FrameQueueTest, ShutdownWakesBlockedProducer) {
    FrameQueue q(2);
    q.push(makeFrame(1));
    q.push(makeFrame(2));
    // Queue is full

    std::atomic<bool> pushReturned{false};
    std::thread producer([&]() {
        // This will block because queue is full
        bool result = q.push(makeFrame(3), 5000);
        EXPECT_FALSE(result);  // Should return false due to shutdown
        pushReturned = true;
    });

    // Give producer time to block
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_FALSE(pushReturned.load());

    q.shutdown();

    producer.join();
    EXPECT_TRUE(pushReturned.load());
}

TEST(FrameQueueTest, WrapAroundBehavior) {
    FrameQueue q(3);

    // Fill and drain multiple times to exercise wrap-around
    for (int round = 0; round < 5; round++) {
        for (int i = 0; i < 3; i++) {
            EXPECT_TRUE(q.push(makeFrame(round * 3 + i)));
        }
        EXPECT_TRUE(q.full());

        for (int i = 0; i < 3; i++) {
            DecodedFrame out;
            EXPECT_TRUE(q.pop(out));
            EXPECT_EQ(out.frameIndex, round * 3 + i);
        }
        EXPECT_TRUE(q.empty());
    }
}

TEST(FrameQueueTest, InvalidCapacityDefaultsToTen) {
    FrameQueue q(0);
    EXPECT_EQ(q.capacity(), 10);

    FrameQueue q2(-5);
    EXPECT_EQ(q2.capacity(), 10);
}

// --- Property-Based Test ---

// Feature: video-transition-buffer, Property 1: Queue capacity invariant
// For any sequence of push and pop operations on a FrameQueue with capacity C,
// the number of frames stored in the queue shall never exceed C.
// **Validates: Requirements 2.1**
RC_GTEST_PROP(FrameQueueProperty, CapacityInvariant, ()) {
    // Generate a capacity between 1 and 50
    int capacity = *rc::gen::inRange(1, 51);
    FrameQueue q(capacity);

    // Generate a sequence of operations: true = push, false = pop
    int numOps = *rc::gen::inRange(50, 200);
    auto ops = *rc::gen::container<std::vector<bool>>(numOps, rc::gen::arbitrary<bool>());

    int64_t frameIdx = 0;
    for (bool doPush : ops) {
        if (doPush) {
            // Non-blocking push attempt (short timeout)
            q.push(makeFrame(frameIdx++), 1);
        } else {
            DecodedFrame out;
            q.pop(out);
        }
        // Invariant: size never exceeds capacity
        RC_ASSERT(q.size() <= capacity);
        RC_ASSERT(q.size() >= 0);
    }
}
