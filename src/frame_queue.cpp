#include "chroma_player/frame_queue.h"

namespace chroma_player {

FrameQueue::FrameQueue(int capacity)
    : capacity_(capacity > 0 ? capacity : 10) {
    buffer_.resize(capacity_);
    InitializeCriticalSection(&cs_);
    InitializeConditionVariable(&notFull_);
}

FrameQueue::~FrameQueue() {
    shutdown();
    DeleteCriticalSection(&cs_);
}

bool FrameQueue::push(DecodedFrame&& frame, DWORD timeoutMs) {
    EnterCriticalSection(&cs_);

    // Wait while queue is full and not shutdown
    while (count_ >= capacity_ && !shutdown_) {
        if (!SleepConditionVariableCS(&notFull_, &cs_, timeoutMs)) {
            // Timeout or error
            if (GetLastError() == ERROR_TIMEOUT) {
                LeaveCriticalSection(&cs_);
                return false;
            }
        }
    }

    if (shutdown_) {
        LeaveCriticalSection(&cs_);
        return false;
    }

    buffer_[tail_] = std::move(frame);
    tail_ = (tail_ + 1) % capacity_;
    count_++;

    LeaveCriticalSection(&cs_);
    return true;
}

bool FrameQueue::pop(DecodedFrame& frame) {
    EnterCriticalSection(&cs_);

    if (count_ == 0) {
        LeaveCriticalSection(&cs_);
        return false;
    }

    frame = std::move(buffer_[head_]);
    buffer_[head_] = DecodedFrame{};  // Clear the slot
    head_ = (head_ + 1) % capacity_;
    count_--;

    // Wake producer if it was waiting for space
    WakeConditionVariable(&notFull_);

    LeaveCriticalSection(&cs_);
    return true;
}

int FrameQueue::size() const {
    EnterCriticalSection(&cs_);
    int s = count_;
    LeaveCriticalSection(&cs_);
    return s;
}

bool FrameQueue::empty() const {
    EnterCriticalSection(&cs_);
    bool e = (count_ == 0);
    LeaveCriticalSection(&cs_);
    return e;
}

bool FrameQueue::full() const {
    EnterCriticalSection(&cs_);
    bool f = (count_ >= capacity_);
    LeaveCriticalSection(&cs_);
    return f;
}

int FrameQueue::capacity() const {
    return capacity_;
}

void FrameQueue::clear() {
    EnterCriticalSection(&cs_);
    for (int i = 0; i < capacity_; i++) {
        buffer_[i] = DecodedFrame{};
    }
    head_ = 0;
    tail_ = 0;
    count_ = 0;
    // Wake producer in case it was waiting
    WakeConditionVariable(&notFull_);
    LeaveCriticalSection(&cs_);
}

void FrameQueue::shutdown() {
    EnterCriticalSection(&cs_);
    shutdown_ = true;
    WakeAllConditionVariable(&notFull_);
    LeaveCriticalSection(&cs_);
}

bool FrameQueue::isShutdown() const {
    EnterCriticalSection(&cs_);
    bool s = shutdown_;
    LeaveCriticalSection(&cs_);
    return s;
}

} // namespace chroma_player
