#pragma once

#include <vector>
#include <cstdint>

#ifdef _WIN32
#include <windows.h>
#endif

namespace chroma_player {

struct DecodedFrame {
    std::vector<uint8_t> data;  // BGRA pixel data
    int width = 0;
    int height = 0;
    int64_t frameIndex = 0;     // Frame sequence number for debugging

    bool empty() const { return data.empty(); }
};

class FrameQueue {
public:
    explicit FrameQueue(int capacity = 10);
    ~FrameQueue();

    // Non-copyable, non-movable
    FrameQueue(const FrameQueue&) = delete;
    FrameQueue& operator=(const FrameQueue&) = delete;

    // Producer interface (called by DecodeWorker)
    // Blocks until space is available, shutdown is signaled, or timeout expires.
    // Returns true if frame was pushed, false if shutdown or timeout.
    bool push(DecodedFrame&& frame, DWORD timeoutMs = 1000);

    // Consumer interface (called by render thread)
    // Non-blocking. Returns true if a frame was popped, false if queue is empty.
    bool pop(DecodedFrame& frame);

    // Query
    int size() const;
    bool empty() const;
    bool full() const;
    int capacity() const;

    // Control
    void clear();
    void shutdown();  // Wake all waiting threads and reject new data
    bool isShutdown() const;

private:
    std::vector<DecodedFrame> buffer_;
    int capacity_;
    int head_ = 0;   // Next position to read from
    int tail_ = 0;   // Next position to write to
    int count_ = 0;
    bool shutdown_ = false;

    mutable CRITICAL_SECTION cs_;
    CONDITION_VARIABLE notFull_;  // Producer waits on this
};

} // namespace chroma_player
