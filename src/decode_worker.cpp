#include "chroma_player/decode_worker.h"
#include "chroma_player/video_decoder.h"
#include "chroma_player/frame_queue.h"

#include <vector>

namespace chroma_player {

DecodeWorker::DecodeWorker() {
    InitializeCriticalSection(&switchCs_);
}

DecodeWorker::~DecodeWorker() {
    stop();
    DeleteCriticalSection(&switchCs_);
}

void DecodeWorker::start(VideoDecoder* decoder, FrameQueue* queue) {
    if (running_.load()) {
        stop();
    }

    decoder_ = decoder;
    queue_ = queue;
    frameIndex_ = 0;
    running_.store(true);

    thread_ = std::thread(&DecodeWorker::threadFunc, this);
}

void DecodeWorker::stop() {
    if (!running_.load()) {
        return;
    }

    running_.store(false);

    // The thread may be blocked on queue_->push(), so shut down the queue
    // to unblock it. The caller is responsible for managing queue lifecycle.
    if (queue_) {
        queue_->shutdown();
    }

    if (thread_.joinable()) {
        thread_.join();
    }

    decoder_ = nullptr;
    queue_ = nullptr;
}

void DecodeWorker::switchDecoder(VideoDecoder* newDecoder) {
    EnterCriticalSection(&switchCs_);
    pendingDecoder_ = newDecoder;
    switchRequested_.store(true);
    LeaveCriticalSection(&switchCs_);
}

void DecodeWorker::setLooping(bool loop) {
    looping_.store(loop);
}

bool DecodeWorker::isRunning() const {
    return running_.load();
}

bool DecodeWorker::didLoopComplete() {
    return loopCompleted_.exchange(false);
}

void DecodeWorker::threadFunc() {
    while (running_.load()) {
        // Check for decoder switch request
        if (switchRequested_.load()) {
            EnterCriticalSection(&switchCs_);
            if (pendingDecoder_) {
                decoder_ = pendingDecoder_;
                pendingDecoder_ = nullptr;
                frameIndex_ = 0;
            }
            switchRequested_.store(false);
            LeaveCriticalSection(&switchCs_);

            // Clear the queue so stale frames from old decoder are discarded
            if (queue_) {
                queue_->clear();
            }
        }

        if (!decoder_ || !queue_) {
            // No decoder or queue available, sleep briefly and retry
            Sleep(1);
            continue;
        }

        // Decode one frame
        int width = decoder_->getWidth();
        int height = decoder_->getHeight();

        if (width <= 0 || height <= 0) {
            Sleep(1);
            continue;
        }

        DecodedFrame frame;
        frame.width = width;
        frame.height = height;
        frame.data.resize(static_cast<size_t>(width) * height * 4);
        frame.frameIndex = frameIndex_;

        bool decoded = decoder_->getNextFrame(frame.data.data(), width, height);

        if (!decoded) {
            // End of video
            loopCompleted_.store(true);
            if (looping_.load()) {
                // Seek back to beginning for loop
                decoder_->seekToFrame(0);
            } else {
                // Not looping, just wait until stopped or decoder is switched
                Sleep(1);
            }
            continue;
        }

        frameIndex_++;

        // Push frame to queue (blocks if full, returns false on shutdown)
        if (!queue_->push(std::move(frame))) {
            // Queue was shut down or timed out
            if (!running_.load()) {
                break;
            }
            // Timeout: retry on next iteration
        }
    }
}

} // namespace chroma_player
