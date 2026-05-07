#include "chroma_player/preload_worker.h"
#include "chroma_player/video_decoder.h"

namespace chroma_player {

PreloadWorker::PreloadWorker(int preloadFrameCount)
    : preloadFrameCount_(preloadFrameCount > 0 ? preloadFrameCount : 5) {
    InitializeCriticalSection(&resultCs_);
}

PreloadWorker::~PreloadWorker() {
    cancel();
    if (thread_.joinable()) {
        thread_.join();
    }
    DeleteCriticalSection(&resultCs_);
}

void PreloadWorker::startPreload(const std::string& videoPath) {
    // Cancel any existing preload
    cancel();
    if (thread_.joinable()) {
        thread_.join();
    }

    // Reset state for new preload
    ready_.store(false);
    failed_.store(false);
    cancelled_.store(false);

    EnterCriticalSection(&resultCs_);
    result_ = PreloadResult{};
    LeaveCriticalSection(&resultCs_);

    // Launch background thread
    thread_ = std::thread(&PreloadWorker::threadFunc, this, videoPath);
}

bool PreloadWorker::isReady() const {
    return ready_.load();
}

bool PreloadWorker::hasFailed() const {
    return failed_.load();
}

PreloadResult PreloadWorker::takeResult() {
    EnterCriticalSection(&resultCs_);
    PreloadResult r = std::move(result_);
    result_ = PreloadResult{};
    LeaveCriticalSection(&resultCs_);
    return r;
}

void PreloadWorker::cancel() {
    cancelled_.store(true);
}

void PreloadWorker::threadFunc(const std::string& videoPath) {
    auto decoder = std::make_unique<VideoDecoder>();

    // Try to open the video file
    if (!decoder->open(videoPath)) {
        EnterCriticalSection(&resultCs_);
        result_.success = false;
        result_.errorMessage = "Failed to open video file: " + videoPath;
        LeaveCriticalSection(&resultCs_);
        failed_.store(true);
        ready_.store(true);
        return;
    }

    // Check for cancellation after open
    if (cancelled_.load()) {
        decoder->close();
        return;
    }

    int width = decoder->getWidth();
    int height = decoder->getHeight();
    double fps = decoder->getFrameRate();

    if (width <= 0 || height <= 0) {
        EnterCriticalSection(&resultCs_);
        result_.success = false;
        result_.errorMessage = "Invalid video dimensions: " + videoPath;
        LeaveCriticalSection(&resultCs_);
        failed_.store(true);
        ready_.store(true);
        return;
    }

    // Pre-decode N frames
    std::vector<DecodedFrame> frames;
    frames.reserve(preloadFrameCount_);

    for (int i = 0; i < preloadFrameCount_; ++i) {
        if (cancelled_.load()) {
            decoder->close();
            return;
        }

        DecodedFrame frame;
        frame.width = width;
        frame.height = height;
        frame.data.resize(static_cast<size_t>(width) * height * 4);
        frame.frameIndex = i;

        if (!decoder->getNextFrame(frame.data.data(), width, height)) {
            // Video shorter than preloadFrameCount_ — that's okay, use what we have
            break;
        }

        frames.push_back(std::move(frame));
    }

    // Check for cancellation before storing result
    if (cancelled_.load()) {
        decoder->close();
        return;
    }

    // Store result
    EnterCriticalSection(&resultCs_);
    result_.success = true;
    result_.decoder = std::move(decoder);
    result_.frames = std::move(frames);
    result_.fps = fps;
    result_.width = width;
    result_.height = height;
    LeaveCriticalSection(&resultCs_);

    ready_.store(true);
}

} // namespace chroma_player
