#pragma once

#include <atomic>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace chroma_player {

class VideoDecoder;
class FrameQueue;

class DecodeWorker {
public:
    DecodeWorker();
    ~DecodeWorker();

    // Non-copyable, non-movable
    DecodeWorker(const DecodeWorker&) = delete;
    DecodeWorker& operator=(const DecodeWorker&) = delete;

    // Start decode thread with given decoder and target queue
    void start(VideoDecoder* decoder, FrameQueue* queue);

    // Stop the decode thread (blocks until thread exits)
    void stop();

    // Switch to a new decoder (thread-safe, used for video transitions)
    // The caller retains ownership of the decoder.
    void switchDecoder(VideoDecoder* newDecoder);

    // Set whether the video should loop (seek to frame 0 at end)
    void setLooping(bool loop);

    bool isRunning() const;

    // Check if a loop just completed (and reset the flag)
    bool didLoopComplete();

private:
    void threadFunc();

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> looping_{true};

    VideoDecoder* decoder_ = nullptr;
    FrameQueue* queue_ = nullptr;

    // Synchronization for decoder switching
    CRITICAL_SECTION switchCs_;
    VideoDecoder* pendingDecoder_ = nullptr;
    std::atomic<bool> switchRequested_{false};

    // Frame index counter for debugging
    int64_t frameIndex_ = 0;

    // Loop completion notification
    std::atomic<bool> loopCompleted_{false};
};

} // namespace chroma_player
