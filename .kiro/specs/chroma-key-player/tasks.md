# Implementation Plan: Chroma Key Desktop Player

## Overview

使用C++实现色键透明桌面视频播放器，基于FFmpeg解码、Win32 Layered Window渲染、pybind11 Python接口。采用增量构建方式，从核心组件开始逐步集成。

## Tasks

- [x] 1. Set up project structure and build system
  - Create CMakeLists.txt with FFmpeg, pybind11, GTest, Rapidcheck dependencies
  - Create directory structure: src/, include/, tests/, python/
  - Define core header files with interfaces
  - _Requirements: 4.5_

- [x] 2. Implement ConfigManager
  - [x] 2.1 Implement JSON config file parsing with nlohmann/json
    - Parse chroma key color, tolerance, transition mode, default video path, window size
    - Provide default values for all fields when config is missing or malformed
    - _Requirements: 1.3, 1.4, 5.3_
  - [ ]* 2.2 Write unit tests for ConfigManager
    - Test default values, custom values, malformed JSON, missing file
    - _Requirements: 1.3, 1.4, 5.3_

- [x] 3. Implement ChromaKeyRenderer
  - [x] 3.1 Implement pixel-level chroma key processing
    - Process BGRA buffer in-place, set alpha=0 for pixels within tolerance of key color
    - Use Euclidean distance in RGB space for tolerance matching
    - _Requirements: 1.1, 1.4_
  - [ ]* 3.2 Write property test for chroma key processing
    - **Property 1: Chroma key transparency**
    - **Validates: Requirements 1.1, 1.4**

- [x] 4. Implement playback schedule calculation
  - [x] 4.1 Implement PlaybackSchedule class
    - Calculate complete loop count, ping-pong duration, and frame sequences
    - Handle edge cases: remainder == 0, duration < video duration, very short videos
    - _Requirements: 6.1, 6.2, 7.1, 7.2, 7.3, 7.4_
  - [x]* 4.2 Write property test for playback schedule total duration
    - **Property 3: Playback schedule total duration**
    - **Validates: Requirements 6.1, 6.2, 7.1**
  - [x]* 4.3 Write property test for ping-pong frame sequence
    - **Property 4: Ping-pong frame sequence returns to origin**
    - **Validates: Requirements 7.3, 7.4**
  - [x]* 4.4 Write property test for no ping-pong when evenly divisible
    - **Property 5: Playback schedule no ping-pong when evenly divisible**
    - **Validates: Requirements 7.2**

- [x] 5. Implement VideoDecoder
  - [x] 5.1 Implement FFmpeg-based video decoding
    - Open video file, decode frames to BGRA format using swscale
    - Support seek-to-frame for ping-pong reverse playback
    - Expose video metadata (duration, fps, dimensions, total frames)
    - _Requirements: 3.1, 6.2, 7.3_
  - [ ]* 5.2 Write unit tests for VideoDecoder
    - Test open/close, invalid file handling, metadata retrieval
    - _Requirements: 3.3, 4.3_

- [x] 6. Implement AudioDecoder and AudioPlayer
  - [x] 6.1 Implement FFmpeg-based audio decoding to PCM
    - Decode audio to 16-bit PCM, resample if needed using swresample
    - _Requirements: 8.1_
  - [x] 6.2 Implement WASAPI-based audio playback
    - Initialize audio device, submit PCM buffers, support play/stop
    - _Requirements: 8.1, 8.2, 8.3_
  - [ ]* 6.3 Write unit tests for AudioDecoder
    - Test open/close, invalid file handling
    - _Requirements: 4.4_

- [x] 7. Implement LayeredWindow
  - [x] 7.1 Create borderless Win32 layered window
    - Use WS_POPUP | WS_VISIBLE, WS_EX_LAYERED | WS_EX_TOPMOST
    - Implement UpdateLayeredWindow with per-pixel alpha BLENDFUNCTION
    - _Requirements: 1.2, 2.1_
  - [x] 7.2 Implement window drag and resize
    - Handle WM_NCHITTEST for drag-to-move on content area
    - Handle resize via window edges, maintain aspect ratio
    - _Requirements: 2.2, 2.3, 2.4_
  - [ ]* 7.3 Write property test for aspect ratio calculation
    - **Property 2: Aspect ratio preservation**
    - **Validates: Requirements 2.4**

- [x] 8. Implement PlaybackController
  - [x] 8.1 Implement main playback loop and state machine
    - States: Idle → PlayingDefault → PlayingCustom → PingPong → PlayingDefault
    - Frame timing using high-resolution timer
    - Coordinate VideoDecoder, ChromaKeyRenderer, LayeredWindow per frame
    - _Requirements: 3.1, 3.2, 6.1, 6.2_
  - [x] 8.2 Implement custom playback with ping-pong ending
    - Use PlaybackSchedule to drive frame sequencing
    - Implement reverse playback via frame seeking
    - Resume default video after completion
    - _Requirements: 7.1, 7.3, 7.4, 7.5_
  - [x] 8.3 Implement transition mode handling
    - Immediate mode: stop current, start new immediately
    - Wait mode: queue request, start after current loop ends
    - Thread-safe request queue with mutex
    - _Requirements: 5.1, 5.2_
  - [x] 8.4 Integrate audio playback
    - Start audio synchronized with video
    - Stop audio naturally at end, no looping
    - Continue audio during ping-pong without modification
    - _Requirements: 8.1, 8.2, 8.3, 8.4_

- [x] 9. Checkpoint - Core functionality verification
  - Ensure all tests pass, ask the user if questions arise.

- [x] 10. Implement Python interface
  - [x] 10.1 Create pybind11 module with start/play/stop functions
    - start(config_path): launch player in background thread
    - play(video_path, audio_path, duration): send play command
    - stop(): shutdown player
    - Return error codes for invalid inputs
    - _Requirements: 4.1, 4.2, 4.3, 4.4, 4.5_
  - [ ]* 10.2 Write integration tests for Python interface
    - Test function signatures, error codes for invalid paths
    - _Requirements: 4.1, 4.3, 4.4_

- [x] 11. Final integration and wiring
  - [x] 11.1 Create main entry point and application startup
    - Parse command-line arguments for config path
    - Initialize all components, start default playback
    - Handle graceful shutdown
    - _Requirements: 3.1, 3.3_
  - [x] 11.2 Create sample config.json and test assets
    - Provide example configuration file with documented fields
    - Include instructions for generating test video with blue background
    - _Requirements: 1.3, 1.4, 5.3_

- [x] 12. Final checkpoint - Ensure all tests pass
  - Ensure all tests pass, ask the user if questions arise.

## Notes

- Tasks marked with `*` are optional and can be skipped for faster MVP
- FFmpeg libraries (libavformat, libavcodec, libswscale, libswresample, libavutil) must be available
- pybind11 generates a .pyd file on Windows that Python can directly import
- Rapidcheck is used for property-based testing, Google Test for unit tests
- Each property test runs minimum 100 iterations
