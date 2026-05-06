# Requirements Document

## Introduction

一个特殊的桌面视频播放器，能够将视频中指定的单一背景色（默认#0000FF）实时替换为透明，实现无边框悬浮在桌面上的效果。使用C++编写核心逻辑，并提供Python可调用的接口。支持默认视频循环播放、外部触发播放指定视频/音频、乒乓球式往返播放结尾等功能。

## Glossary

- **Player**: 色键透明视频播放器主程序
- **Chroma_Key_Engine**: 负责将指定颜色像素替换为透明的渲染引擎
- **Python_Interface**: 供Python调用的C++接口层（DLL/共享库）
- **Default_Video**: 程序启动时自动循环播放的默认视频文件
- **Ping_Pong_Playback**: 乒乓球式往返播放，在播放时长末尾正向播放一半时间再倒帧播放一半时间
- **Transition_Mode**: 切换模式，决定收到新视频时是立即切换还是等当前视频播放完再切换

## Requirements

### Requirement 1: 色键透明渲染

**User Story:** As a user, I want the player to make the specified background color transparent, so that the video content appears to float on my desktop.

#### Acceptance Criteria

1. WHILE a video frame is being rendered, THE Chroma_Key_Engine SHALL replace all pixels matching the configured key color with transparent pixels
2. THE Player SHALL display the rendered frames in a layered window with per-pixel alpha transparency
3. THE Player SHALL provide a configuration option to set the key color, with #0000FF as the default value
4. THE Player SHALL provide a configuration option to set the color tolerance threshold, with a default value suitable for handling compression artifacts

### Requirement 2: 无边框桌面窗口

**User Story:** As a user, I want the player window to have no border and float on my desktop, so that only the video content is visible.

#### Acceptance Criteria

1. THE Player SHALL create a borderless window with no title bar or system controls
2. THE Player SHALL support window resizing by dragging the window edges or using keyboard shortcuts
3. THE Player SHALL support window repositioning by dragging the video content area
4. THE Player SHALL maintain the video aspect ratio when resizing the window

### Requirement 3: 默认视频循环播放

**User Story:** As a user, I want the player to automatically loop a default video on startup, so that there is always content displayed.

#### Acceptance Criteria

1. WHEN the Player starts, THE Player SHALL begin looping the configured default video file
2. WHEN the default video reaches its end, THE Player SHALL seamlessly restart from the beginning
3. IF the default video file is missing or unreadable, THEN THE Player SHALL display a transparent window and log an error

### Requirement 4: Python接口

**User Story:** As a developer, I want to call the player from Python with video path, audio path, and duration parameters, so that I can integrate it into my automation workflow.

#### Acceptance Criteria

1. THE Python_Interface SHALL expose a function accepting three parameters: video file path, audio file path, and playback duration in seconds
2. WHEN the Python_Interface receives valid parameters, THE Player SHALL load the specified video and audio files
3. IF the video file path is invalid, THEN THE Python_Interface SHALL return an error code and THE Player SHALL continue playing the current content
4. IF the audio file path is invalid, THEN THE Player SHALL play the video without audio and log a warning
5. THE Python_Interface SHALL be implemented as a shared library (DLL on Windows) callable via ctypes or pybind11

### Requirement 5: 视频切换行为

**User Story:** As a user, I want to control whether new videos interrupt the current playback or wait, so that transitions feel smooth.

#### Acceptance Criteria

1. WHERE Transition_Mode is set to "immediate", WHEN the Python_Interface receives new parameters, THE Player SHALL stop the current video and begin playing the new video immediately
2. WHERE Transition_Mode is set to "wait", WHEN the Python_Interface receives new parameters, THE Player SHALL queue the new video and play it after the current video finishes its current loop
3. THE Player SHALL provide a configuration option to set the Transition_Mode

### Requirement 6: 指定时长播放与视频循环

**User Story:** As a user, I want the video to play for exactly the specified duration, looping if necessary, so that playback timing is precise.

#### Acceptance Criteria

1. WHEN a playback duration is specified, THE Player SHALL play the video for exactly that duration
2. WHILE the specified duration has not elapsed AND the video reaches its end, THE Player SHALL loop the video from the beginning
3. WHEN the video duration is greater than or equal to the specified playback duration, THE Player SHALL play only the portion needed to fill the duration

### Requirement 7: 乒乓球式往返播放结尾

**User Story:** As a user, I want the video to smoothly return to its first frame at the end of playback, so that the transition back to the default video is seamless.

#### Acceptance Criteria

1. THE Player SHALL calculate the ping-pong duration as: ping_pong_duration = (playback_duration mod video_duration) when the remainder is non-zero, ensuring the final frame equals the first frame
2. WHEN the remainder (playback_duration mod video_duration) is zero, THE Player SHALL play complete loops without ping-pong playback
3. WHILE in Ping_Pong_Playback mode, THE Player SHALL play forward for half the ping-pong duration then play frames in reverse for the remaining half
4. WHEN Ping_Pong_Playback completes, THE Player SHALL ensure the final displayed frame is identical to the first frame of the video
5. WHEN Ping_Pong_Playback completes, THE Player SHALL resume looping the default video

### Requirement 8: 音频同步播放

**User Story:** As a user, I want audio to play synchronized with the video, so that the experience is complete.

#### Acceptance Criteria

1. WHEN an audio file is provided, THE Player SHALL play the audio synchronized with the video start
2. WHEN the playback duration exceeds the audio duration, THE Player SHALL stop audio at its natural end without looping
3. WHEN Ping_Pong_Playback begins, THE Player SHALL continue playing audio without modification until the audio ends naturally or playback completes
4. WHEN playing the default video, THE Player SHALL play without audio
