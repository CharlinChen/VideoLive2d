#pragma once

#include "chroma_player/frame_queue.h"

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace chroma_player {

class VideoDecoder;

struct PreloadResult {
    bool success = false;
    std::string errorMessage;
    std::unique_ptr<VideoDecoder> decoder;  // Opened decoder, transferred to caller
    std::vector<DecodedFrame> frames;       // Pre-decoded frames
    double fps = 0.0;
    int width = 0;
    int height = 0;
};

class PreloadWorker {
public:
    explicit PreloadWorker(int preloadFrameCount = 5);
    ~PreloadWorker();

    // Non-copyable, non-movable
    PreloadWorker(const PreloadWorker&) = delete;
    PreloadWorker& operator=(const PreloadWorker&) = delete;

    // Start async preloading (non-blocking)
    void startPreload(const std::string& videoPath);

    // Check if preload is complete (success or failure)
    bool isReady() const;

    // Check if preload failed
    bool hasFailed() const;

    // Take the preload result (can only be called once after isReady() returns true)
    PreloadResult takeResult();

    // Cancel current preload
    void cancel();

private:
    void threadFunc(const std::string& videoPath);

    int preloadFrameCount_;
    std::thread thread_;
    std::atomic<bool> ready_{false};
    std::atomic<bool> failed_{false};
    std::atomic<bool> cancelled_{false};

    CRITICAL_SECTION resultCs_;
    PreloadResult result_;
};

} // namespace chroma_player
