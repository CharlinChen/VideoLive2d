# Implementation Plan: Video Transition Buffer

## Overview

为色键透明视频播放器引入帧缓冲和异步预加载机制，消除视频切换时的卡顿。基于生产者-消费者模式，使用后台线程解码帧到队列，渲染线程从队列取帧显示。

## Tasks

- [x] 1. Implement FrameQueue
  - [x] 1.1 Create FrameQueue class with thread-safe ring buffer
    - Create `include/chroma_player/frame_queue.h` and `src/frame_queue.cpp`
    - Implement fixed-capacity ring buffer using `std::vector<DecodedFrame>`
    - Use Windows CRITICAL_SECTION + CONDITION_VARIABLE for synchronization
    - `push()` blocks when full (with timeout), `pop()` is non-blocking
    - Implement `clear()`, `shutdown()`, `size()`, `empty()`, `full()`
    - _Requirements: 2.1, 2.3, 2.4_
  - [ ]* 1.2 Write property test for queue capacity invariant
    - **Property 1: Queue capacity invariant**
    - **Validates: Requirements 2.1**
  - [ ]* 1.3 Write unit tests for FrameQueue
    - Test push/pop ordering, full/empty boundary, shutdown behavior
    - _Requirements: 2.1, 2.3, 2.4_

- [x] 2. Implement DecodeWorker
  - [x] 2.1 Create DecodeWorker class with background decode thread
    - Create `include/chroma_player/decode_worker.h` and `src/decode_worker.cpp`
    - Background thread continuously decodes frames from VideoDecoder into FrameQueue
    - Support looping (seek to frame 0 when video ends)
    - Support decoder switching (for video transitions)
    - Thread-safe start/stop/switchDecoder operations
    - _Requirements: 1.1, 1.2, 2.2_

- [x] 3. Implement PreloadWorker
  - [x] 3.1 Create PreloadWorker class for async video preloading
    - Create `include/chroma_player/preload_worker.h` and `src/preload_worker.cpp`
    - Open video file and decode first N frames in background thread
    - Expose `isReady()`, `hasFailed()`, `takeResult()`, `cancel()`
    - Transfer ownership of opened VideoDecoder to caller via PreloadResult
    - _Requirements: 1.1, 1.3, 1.4_
  - [ ]* 3.2 Write property test for preload readiness
    - **Property 2: Preload readiness after N frames**
    - **Validates: Requirements 1.3**

- [x] 4. Extend ConfigManager for buffer settings
  - [x] 4.1 Add buffer configuration parsing
    - Add `BufferConfig` struct with `preloadFrames` (default 5) and `queueCapacity` (default 10)
    - Parse `"buffer"` section from config.json
    - Validate values: use defaults for zero/negative values with warning log
    - _Requirements: 4.1, 4.2, 4.3_
  - [ ]* 4.2 Write property test for invalid buffer config
    - **Property 5: Invalid buffer config defaults to safe values**
    - **Validates: Requirements 4.3**

- [x] 5. Checkpoint - Verify new components
  - Ensure all tests pass, ask the user if questions arise.

- [x] 6. Refactor PlaybackController to use buffered playback
  - [x] 6.1 Integrate FrameQueue and DecodeWorker into main loop
    - Initialize FrameQueue and DecodeWorker in `initialize()`
    - Change `handleDefaultPlayback()` to pop frames from queue instead of direct decode
    - Change `handleCustomPlayback()` to pop frames from queue
    - Cache last frame in `lastFrame_` for display when queue is empty
    - _Requirements: 2.3, 3.1_
  - [x] 6.2 Integrate PreloadWorker for video transitions
    - Add `WaitingForPreload` state to PlaybackState enum
    - In `startCustomVideo()`: launch PreloadWorker instead of synchronous open
    - In main loop: check PreloadWorker readiness, transfer frames to queue when ready
    - Swap DecodeWorker's decoder to the preloaded one
    - _Requirements: 1.1, 1.2, 1.3, 3.1, 3.3_
  - [x] 6.3 Implement default video pre-buffering on resume
    - When ping-pong is nearing completion, start preloading default video
    - In `resumeDefaultPlayback()`: use preloaded decoder and frames
    - _Requirements: 3.2_

- [x] 7. Update CMakeLists.txt
  - [x] 7.1 Add new source files to build
    - Add frame_queue.cpp, decode_worker.cpp, preload_worker.cpp to chroma_player_core
    - Add new test files to test target
    - _Requirements: all_

- [x] 8. Final checkpoint - Ensure all tests pass
  - Ensure all tests pass, ask the user if questions arise.

## Notes

- Tasks marked with `*` are optional and can be skipped for faster MVP
- FrameQueue uses Windows CRITICAL_SECTION + CONDITION_VARIABLE (consistent with existing codebase)
- PreloadWorker transfers VideoDecoder ownership to avoid re-opening files
- Memory usage: queue_capacity × width × height × 4 bytes per video resolution
- Rapidcheck is used for property-based testing, Google Test for unit tests
- Each property test runs minimum 100 iterations
