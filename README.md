# Live2D Desktop Video Player

![Demo](demo.gif)

一个 Windows 桌面色键透明视频播放器，能够将视频中指定的背景色实时替换为透明，实现无边框悬浮在桌面上的效果。实现伪Live2D。

## 功能特性

- **色键透明渲染** — 实时将指定颜色（默认蓝色 #0000FF）替换为透明，支持抗锯齿软边缘
- **无边框桌面窗口** — 视频内容直接悬浮在桌面上，支持拖动和调整大小
- **默认视频循环播放** — 启动后自动循环播放配置的默认视频
- **Python 接口** — 通过 Python 脚本控制播放，支持指定视频/音频/时长
- **乒乓球式往返播放** — 播放结束时平滑回到第一帧，无缝切换回默认视频
- **音频同步播放** — 支持与视频同步播放音频文件
- **无缝视频切换** — 后台预加载 + 帧队列缓冲，视频切换零卡顿
- **异步帧缓冲** — 生产者-消费者模式，后台解码线程持续填充帧队列，渲染线程从队列取帧

## 构建

### 依赖

- CMake 3.16+
- C++17 编译器（MinGW-w64 / MSVC）
- FFmpeg 开发库（libavformat, libavcodec, libswscale, libswresample, libavutil）
- Windows SDK（用于 Win32 API）

### 编译步骤

```bash
git clone --recursive https://github.com/CharlinChen/VideoLive2d.git
cd VideoLive2d
mkdir build && cd build
cmake .. -DFFMPEG_ROOT=/path/to/ffmpeg
cmake --build .
```

### 运行测试

```bash
cd build
./chroma_player_tests
```

## 使用

### 直接运行

```bash
./chroma_player.exe --config config.json
```

### Python 调用

```python
import sys
sys.path.insert(0, "python")
import chroma_player

# 启动播放器
chroma_player.start("config.json")

# 播放自定义视频（视频路径, 音频路径, 时长秒数）
chroma_player.play("video.mp4", "audio.mp3", 10.0)

# 停止
chroma_player.stop()
```

## 配置文件

```json
{
    "default_video": "example_video.mp4",
    "chroma_key": {
        "color": "#0000FF",
        "tolerance": 120
    },
    "transition_mode": "immediate",
    "window": {
        "width": 800,
        "height": 800,
        "x": 200,
        "y": 200
    },
    "buffer": {
        "preload_frames": 10,
        "queue_capacity": 15
    }
}
```

| 字段 | 说明 |
|------|------|
| `default_video` | 启动时循环播放的默认视频 |
| `chroma_key.color` | 要透明化的背景色（十六进制） |
| `chroma_key.tolerance` | 颜色容差，越大匹配范围越广 |
| `transition_mode` | 切换模式：`immediate`（立即）或 `wait`（等当前循环结束） |
| `window` | 窗口初始尺寸和位置 |
| `buffer.preload_frames` | 切换视频时预加载的帧数（默认 5） |
| `buffer.queue_capacity` | 帧队列容量，越大越平滑但占用更多内存（默认 10） |

## 架构

```
渲染线程: MainLoop → pop(FrameQueue) → ChromaKey → LayeredWindow
解码线程: DecodeWorker → decode(VideoDecoder) → push(FrameQueue)
预加载线程: PreloadWorker → open + decode N frames → 就绪信号
```

视频切换流程：
1. 收到播放请求 → 后台 PreloadWorker 打开新视频并预解码 N 帧
2. 当前视频继续正常播放（wait 模式等循环结束，immediate 模式立即切换）
3. 预加载就绪 → 帧队列切换到新视频数据源，首帧立即显示

## 项目结构

```
├── src/                  # C++ 源码
├── include/              # 头文件
├── tests/                # 单元测试和属性测试
├── python/               # Python 接口
├── third_party/          # 第三方库（googletest, rapidcheck, nlohmann/json）
├── config.json           # 示例配置文件
├── example.py            # Python 调用示例
└── CMakeLists.txt        # 构建配置
```

## License

MIT License
