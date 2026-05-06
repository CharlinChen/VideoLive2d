# Design Document: Chroma Key Desktop Player

## Overview

本项目实现一个Windows桌面色键透明视频播放器。核心技术栈：

- **视频解码**: FFmpeg (libavformat, libavcodec, libswscale) 解码视频帧为BGRA格式
- **音频播放**: FFmpeg解码 + Windows WASAPI/DirectSound播放
- **透明渲染**: Win32 Layered Window + UpdateLayeredWindow 实现逐像素alpha透明
- **色键处理**: CPU像素级处理，将匹配色键的像素alpha设为0
- **Python接口**: pybind11 生成 .pyd 模块，Python可直接import调用
- **构建系统**: CMake

## Architecture

```mermaid
graph TB
    subgraph Python Layer
        PY[Python Script] -->|import & call| PYBIND[pybind11 Module]
    end

    subgraph C++ Core
        PYBIND -->|play command| CTRL[PlaybackController]
        CTRL -->|decode| DEC[VideoDecoder]
        CTRL -->|decode| ADEC[AudioDecoder]
        CTRL -->|render| REN[ChromaKeyRenderer]
        CTRL -->|play| AUDIO[AudioPlayer]
        DEC -->|frames| REN
        ADEC -->|samples| AUDIO
        REN -->|BGRA bitmap| WIN[LayeredWindow]
        CFG[ConfigManager] -->|settings| CTRL
        CFG -->|key color| REN
    end

    subgraph System
        WIN -->|UpdateLayeredWindow| DESKTOP[Windows Desktop]
        AUDIO -->|WASAPI| SPEAKER[Audio Output]
    end
```

## Components and Interfaces

### 1. VideoDecoder

负责使用FFmpeg解码视频文件为BGRA帧序列。

```cpp
class VideoDecoder {
public:
    bool open(const std::string& filePath);
    void close();
    
    // 获取下一帧，返回BGRA数据
    bool getNextFrame(uint8_t* buffer, int width, int height);
    
    // 定位到指定帧（用于倒帧播放）
    bool seekToFrame(int64_t frameIndex);
    
    // 获取视频信息
    double getDuration() const;      // 秒
    double getFrameRate() const;
    int getWidth() const;
    int getHeight() const;
    int64_t getTotalFrames() const;
    
private:
    AVFormatContext* formatCtx_ = nullptr;
    AVCodecContext* codecCtx_ = nullptr;
    SwsContext* swsCtx_ = nullptr;
    int videoStreamIndex_ = -1;
};
```

### 2. AudioDecoder

解码音频文件为PCM数据。

```cpp
class AudioDecoder {
public:
    bool open(const std::string& filePath);
    void close();
    
    // 获取PCM采样数据
    int readSamples(uint8_t* buffer, int maxBytes);
    
    int getSampleRate() const;
    int getChannels() const;
    double getDuration() const;
    
private:
    AVFormatContext* formatCtx_ = nullptr;
    AVCodecContext* codecCtx_ = nullptr;
    SwrContext* swrCtx_ = nullptr;
};
```

### 3. ChromaKeyRenderer

将BGRA帧中匹配色键的像素alpha设为0。

```cpp
struct ChromaKeyConfig {
    uint8_t keyR = 0;
    uint8_t keyG = 0;
    uint8_t keyB = 255;  // 默认 #0000FF
    int tolerance = 30;   // 颜色容差
};

class ChromaKeyRenderer {
public:
    void setConfig(const ChromaKeyConfig& config);
    
    // 原地处理帧数据，将匹配像素的alpha设为0
    void processFrame(uint8_t* bgraData, int width, int height);
    
private:
    ChromaKeyConfig config_;
};
```

### 4. AudioPlayer

使用Windows WASAPI播放PCM音频数据。

```cpp
class AudioPlayer {
public:
    bool initialize(int sampleRate, int channels, int bitsPerSample);
    void shutdown();
    
    void play();
    void stop();
    void submitBuffer(const uint8_t* data, int size);
    
    bool isPlaying() const;
};
```

### 5. LayeredWindow

管理无边框透明窗口。

```cpp
class LayeredWindow {
public:
    bool create(int width, int height);
    void destroy();
    
    // 用BGRA数据更新窗口内容
    void updateFrame(const uint8_t* bgraData, int width, int height);
    
    // 窗口操作
    void resize(int width, int height);
    void setPosition(int x, int y);
    
    HWND getHandle() const;
    
private:
    HWND hwnd_ = nullptr;
    HDC hdcMem_ = nullptr;
    HBITMAP hBitmap_ = nullptr;
    // 拖拽支持
    bool dragging_ = false;
    POINT dragStart_ = {};
};
```

### 6. PlaybackController

核心控制器，管理播放状态和逻辑。

```cpp
enum class PlaybackState {
    Idle,
    PlayingDefault,
    PlayingCustom,
    PingPong
};

enum class TransitionMode {
    Immediate,
    WaitForEnd
};

struct PlayRequest {
    std::string videoPath;
    std::string audioPath;
    double durationSeconds;
};

class PlaybackController {
public:
    bool initialize(const std::string& configPath);
    void shutdown();
    
    // 开始播放默认视频
    void startDefaultPlayback();
    
    // 接收外部播放请求
    int playCustom(const std::string& videoPath, 
                   const std::string& audioPath, 
                   double duration);
    
    // 主循环（在独立线程运行）
    void runLoop();
    
private:
    void handleDefaultPlayback();
    void handleCustomPlayback();
    void handlePingPongPlayback();
    
    // 计算乒乓球参数
    void calculatePingPong(double videoDuration, double playDuration);
    
    PlaybackState state_ = PlaybackState::Idle;
    TransitionMode transitionMode_ = TransitionMode::Immediate;
    
    std::unique_ptr<VideoDecoder> videoDecoder_;
    std::unique_ptr<AudioDecoder> audioDecoder_;
    std::unique_ptr<ChromaKeyRenderer> renderer_;
    std::unique_ptr<AudioPlayer> audioPlayer_;
    std::unique_ptr<LayeredWindow> window_;
    
    // 乒乓球播放参数
    double pingPongDuration_ = 0;
    double pingPongForwardEnd_ = 0;
    int64_t pingPongStartFrame_ = 0;
    int64_t pingPongPeakFrame_ = 0;
    
    // 线程安全
    std::mutex requestMutex_;
    std::optional<PlayRequest> pendingRequest_;
};
```

### 7. ConfigManager

管理配置文件（JSON格式）。

```cpp
struct AppConfig {
    std::string defaultVideoPath;
    ChromaKeyConfig chromaKey;
    TransitionMode transitionMode = TransitionMode::Immediate;
    int windowWidth = 640;
    int windowHeight = 480;
};

class ConfigManager {
public:
    bool load(const std::string& configPath);
    const AppConfig& getConfig() const;
    
private:
    AppConfig config_;
};
```

### 8. Python Interface (pybind11)

```cpp
// python_interface.cpp
#include <pybind11/pybind11.h>

namespace py = pybind11;

// 全局控制器实例
static PlaybackController* g_controller = nullptr;

int play(const std::string& videoPath, 
         const std::string& audioPath, 
         double duration) {
    if (!g_controller) return -1;
    return g_controller->playCustom(videoPath, audioPath, duration);
}

bool start(const std::string& configPath = "config.json") {
    // 启动播放器（在新线程中）
}

void stop() {
    // 停止播放器
}

PYBIND11_MODULE(chroma_player, m) {
    m.doc() = "Chroma Key Desktop Video Player";
    m.def("start", &start, "Start the player",
          py::arg("config_path") = "config.json");
    m.def("play", &play, "Play a video with audio for specified duration",
          py::arg("video_path"),
          py::arg("audio_path"),
          py::arg("duration"));
    m.def("stop", &stop, "Stop the player");
}
```

## Data Models

### 配置文件格式 (config.json)

```json
{
    "default_video": "default.mp4",
    "chroma_key": {
        "color": "#0000FF",
        "tolerance": 30
    },
    "transition_mode": "immediate",
    "window": {
        "width": 640,
        "height": 480,
        "x": 100,
        "y": 100
    }
}
```

### 播放时序模型

对于指定播放时长D和视频时长V：

```
remainder = D mod V

如果 remainder == 0:
    播放 D/V 次完整循环，无乒乓球

如果 remainder > 0:
    完整循环次数 = floor(D / V) - 1  (少播一次完整循环)
    乒乓球时长 = V + remainder = 从最后一次循环开始到结束的总时长
    
    实际上更简单的理解：
    正常播放时长 = D - remainder
    乒乓球时长 = remainder
    正向播放 = remainder / 2
    倒帧播放 = remainder / 2
    
    完整流程：
    1. 循环播放 floor(D/V) 次完整视频 (耗时 floor(D/V) * V)
    2. 正向播放 remainder/2 秒
    3. 倒帧播放 remainder/2 秒（回到第一帧）
```

### 帧索引计算

```
fps = video frame rate
ping_pong_forward_frames = (remainder / 2) * fps
ping_pong_reverse_frames = (remainder / 2) * fps

正向阶段：从 frame 0 播放到 frame ping_pong_forward_frames
倒帧阶段：从 frame ping_pong_forward_frames 倒放到 frame 0
```


## Correctness Properties

*A property is a characteristic or behavior that should hold true across all valid executions of a system—essentially, a formal statement about what the system should do. Properties serve as the bridge between human-readable specifications and machine-verifiable correctness guarantees.*

### Property 1: Chroma key transparency

*For any* BGRA frame and any configured key color with tolerance T, after chroma key processing, every pixel whose RGB distance from the key color is ≤ T shall have alpha = 0, and every pixel whose RGB distance from the key color is > T shall retain its original alpha value.

**Validates: Requirements 1.1, 1.4**

### Property 2: Aspect ratio preservation

*For any* video with width W and height H, and any target resize width W', the computed height H' shall satisfy: |W'/H' - W/H| < epsilon (where epsilon accounts for integer rounding).

**Validates: Requirements 2.4**

### Property 3: Playback schedule total duration

*For any* positive video duration V and positive playback duration D, the total playback time (complete loops × V + ping-pong duration) shall equal exactly D.

**Validates: Requirements 6.1, 6.2, 7.1**

### Property 4: Ping-pong frame sequence returns to origin

*For any* positive ping-pong duration P and frame rate FPS, the generated frame index sequence shall start at frame 0, increase for P/2 seconds worth of frames, then decrease back to frame 0 at the end. The final frame index shall always be 0.

**Validates: Requirements 7.3, 7.4**

### Property 5: Playback schedule no ping-pong when evenly divisible

*For any* positive video duration V and playback duration D where D mod V == 0, the playback schedule shall consist of exactly D/V complete loops with no ping-pong segment.

**Validates: Requirements 7.2**

## Error Handling

| Scenario | Behavior |
|----------|----------|
| Default video file missing | Log error, display transparent window, wait for commands |
| Custom video file invalid | Return error code via Python interface, continue current playback |
| Custom audio file invalid | Log warning, play video without audio |
| FFmpeg decode error | Skip corrupted frame, continue with next frame |
| Window creation failure | Log fatal error, exit with error code |
| Config file missing | Use all default values |
| Config file malformed | Log warning, use defaults for unparseable fields |
| Seek failure during ping-pong | Fall back to sequential decode from start |

## Testing Strategy

### Property-Based Testing

使用 [Rapidcheck](https://github.com/emil-e/rapidcheck) 作为C++ property-based testing库，配合Google Test。

每个property test运行最少100次迭代。

测试标注格式: `// Feature: chroma-key-player, Property N: <property text>`

### Unit Tests

使用 Google Test (gtest) 框架：

- **ChromaKeyRenderer**: 测试特定颜色值的处理结果
- **ConfigManager**: 测试配置文件解析、默认值、错误处理
- **PlaybackController**: 测试乒乓球时长计算的边界情况
- **VideoDecoder**: 测试文件打开失败的错误处理

### Integration Tests

- 端到端播放流程（使用测试视频文件）
- Python接口调用验证
- 状态切换验证（默认→自定义→乒乓球→默认）

### Test Configuration

```cmake
# CMakeLists.txt test section
find_package(GTest REQUIRED)
find_package(rapidcheck REQUIRED)

add_executable(chroma_player_tests
    tests/test_chroma_key.cpp
    tests/test_playback_schedule.cpp
    tests/test_config.cpp
    tests/test_aspect_ratio.cpp
)

target_link_libraries(chroma_player_tests
    GTest::gtest_main
    rapidcheck
    chroma_player_core
)
```
