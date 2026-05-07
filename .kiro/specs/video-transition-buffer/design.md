# Design Document: Video Transition Buffer

## Overview

解决视频切换瞬间的卡顿问题。当前实现中，`startCustomVideo` 在渲染线程内同步执行文件打开、解码器初始化和首帧解码，导致帧间隔突增（通常 100-500ms），用户感知为明显卡顿。

解决方案：引入生产者-消费者模式的帧缓冲架构。后台解码线程持续预解码帧到队列中，渲染线程从队列取帧显示。视频切换时，新视频在后台预加载，准备好后瞬间切换数据源。

## Architecture

```mermaid
graph TB
    subgraph Render Thread
        LOOP[Main Loop] -->|pop frame| FQ[Frame Queue]
        LOOP -->|apply| CK[ChromaKey]
        CK -->|update| WIN[LayeredWindow]
    end

    subgraph Decode Thread
        DT[DecodeWorker] -->|push frame| FQ
        DT -->|decode| VD[VideoDecoder]
    end

    subgraph Preload Thread
        PL[PreloadWorker] -->|decode N frames| PB[Preload Buffer]
        PL -->|open & decode| VD2[VideoDecoder for next video]
    end

    CTRL[PlaybackController] -->|start preload| PL
    CTRL -->|swap source| DT
    PB -->|transfer to| FQ
```

核心改动：

1. **FrameQueue** — 线程安全的固定容量环形缓冲区，存储已解码的 BGRA 帧
2. **DecodeWorker** — 后台线程，持续从当前 VideoDecoder 解码帧并推入 FrameQueue
3. **PreloadWorker** — 收到切换请求时，在独立线程中打开新视频并预解码前 N 帧
4. **PlaybackController 改造** — 渲染循环从 FrameQueue 取帧而非直接调用 decoder

## Components and Interfaces

### 1. FrameQueue（新增）

线程安全的固定容量帧队列，生产者-消费者模式。

```cpp
struct DecodedFrame {
    std::vector<uint8_t> data;  // BGRA pixel data
    int width;
    int height;
    int64_t frameIndex;         // 帧序号，用于调试
};

class FrameQueue {
public:
    explicit FrameQueue(int capacity = 10);

    // 生产者接口（DecodeWorker 调用）
    // 阻塞直到有空间或被通知停止
    bool push(DecodedFrame&& frame);

    // 消费者接口（渲染线程调用）
    // 非阻塞，如果队列为空返回 false
    bool pop(DecodedFrame& frame);

    // 查询
    int size() const;
    bool empty() const;
    bool full() const;
    int capacity() const;

    // 控制
    void clear();
    void shutdown();  // 唤醒所有等待线程并拒绝新数据

private:
    std::vector<DecodedFrame> buffer_;
    int capacity_;
    int head_ = 0;
    int tail_ = 0;
    int count_ = 0;
    bool shutdown_ = false;

    mutable CRITICAL_SECTION cs_;
    CONDITION_VARIABLE notFull_;   // 生产者等待
    CONDITION_VARIABLE notEmpty_;  // 消费者等待（可选，当前设计消费者非阻塞）
};
```

### 2. DecodeWorker（新增）

后台解码线程，持续从 VideoDecoder 解码帧并推入 FrameQueue。

```cpp
class DecodeWorker {
public:
    DecodeWorker();
    ~DecodeWorker();

    // 启动解码线程，使用给定的 decoder 和目标队列
    void start(VideoDecoder* decoder, FrameQueue* queue);

    // 停止当前解码
    void stop();

    // 切换到新的 decoder（用于视频切换）
    void switchDecoder(VideoDecoder* newDecoder);

    // 通知需要循环（视频到末尾时 seek 回开头）
    void setLooping(bool loop);

    bool isRunning() const;

private:
    void threadFunc();

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> looping_{false};

    VideoDecoder* decoder_ = nullptr;
    FrameQueue* queue_ = nullptr;

    // 用于切换 decoder 的同步
    CRITICAL_SECTION switchCs_;
    VideoDecoder* pendingDecoder_ = nullptr;
    std::atomic<bool> switchRequested_{false};
};
```

### 3. PreloadWorker（新增）

异步预加载器，在后台打开新视频并预解码指定数量的帧。

```cpp
struct PreloadResult {
    bool success;
    std::string errorMessage;
    std::unique_ptr<VideoDecoder> decoder;  // 已打开的 decoder，移交给 DecodeWorker
    std::vector<DecodedFrame> frames;       // 预解码的帧
    double fps;
    int width;
    int height;
};

class PreloadWorker {
public:
    PreloadWorker(int preloadFrameCount = 5);
    ~PreloadWorker();

    // 异步开始预加载（非阻塞）
    void startPreload(const std::string& videoPath);

    // 检查预加载是否完成
    bool isReady() const;

    // 检查是否失败
    bool hasFailed() const;

    // 取走预加载结果（只能调用一次）
    PreloadResult takeResult();

    // 取消当前预加载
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
```

### 4. PlaybackController 改造

主要变更点：

```cpp
class PlaybackController {
    // ... 现有成员 ...

    // 新增成员
    std::unique_ptr<FrameQueue> frameQueue_;
    std::unique_ptr<DecodeWorker> decodeWorker_;
    std::unique_ptr<PreloadWorker> preloadWorker_;

    // 新增：默认视频的预加载器（用于从自定义视频切回时）
    std::unique_ptr<PreloadWorker> defaultPreloader_;

    // 上一帧缓存（队列为空时显示）
    DecodedFrame lastFrame_;

    // 改造后的方法
    void handleDefaultPlayback();   // 从 frameQueue_ pop 帧
    void handleCustomPlayback();    // 从 frameQueue_ pop 帧
    void startCustomVideo(const PlayRequest& request);  // 使用 preloadWorker_
    void resumeDefaultPlayback();   // 使用 defaultPreloader_
};
```

渲染循环改造后的伪代码：

```
void handleDefaultPlayback() {
    // 检查切换请求
    if (hasPendingRequest() && shouldTransitionNow()) {
        // 启动预加载而非直接切换
        preloadWorker_->startPreload(request.videoPath);
        state_ = WaitingForPreload;
        return;
    }

    // 从队列取帧
    DecodedFrame frame;
    if (frameQueue_->pop(frame)) {
        lastFrame_ = frame;  // 缓存
    }
    // 否则使用 lastFrame_（队列暂时为空）

    renderer_->processFrame(lastFrame_.data, w, h);
    window_->updateFrame(lastFrame_.data, w, h);
    sleepUntilNextFrame();
}
```

## Data Models

### 配置文件扩展

在现有 `config.json` 中新增 `buffer` 字段：

```json
{
    "default_video": "default.mp4",
    "chroma_key": { "color": "#0000FF", "tolerance": 30 },
    "transition_mode": "immediate",
    "window": { "width": 640, "height": 480 },
    "buffer": {
        "preload_frames": 5,
        "queue_capacity": 10
    }
}
```

### AppConfig 扩展

```cpp
struct BufferConfig {
    int preloadFrames = 5;    // 预加载帧数
    int queueCapacity = 10;   // 帧队列容量
};

struct AppConfig {
    // ... 现有字段 ...
    BufferConfig buffer;
};
```

### 状态机扩展

新增一个中间状态 `WaitingForPreload`：

```
PlayingDefault ──[play request]──> WaitingForPreload ──[preload ready]──> PlayingCustom
PlayingCustom ──[duration elapsed]──> PingPong ──[complete]──> WaitingForDefault ──[preload ready]──> PlayingDefault
```

## Correctness Properties

*A property is a characteristic or behavior that should hold true across all valid executions of a system—essentially, a formal statement about what the system should do. Properties serve as the bridge between human-readable specifications and machine-verifiable correctness guarantees.*

### Property 1: Queue capacity invariant

*For any* sequence of push and pop operations on a FrameQueue with capacity C, the number of frames stored in the queue shall never exceed C.

**Validates: Requirements 2.1**

### Property 2: Preload readiness after N frames

*For any* valid video file and configured preload count N, once the PreloadWorker has decoded N frames, the `isReady()` method shall return true and the result shall contain exactly N frames.

**Validates: Requirements 1.3**

### Property 3: Hold last frame when queue empty

*For any* state where the FrameQueue is empty, the rendered output frame shall be identical to the previously rendered frame (no blank or garbage frames).

**Validates: Requirements 2.3, 3.1**

### Property 4: Frame timing consistency across transitions

*For any* video transition event, the time interval between any two consecutive rendered frames shall not exceed 2× the normal frame duration (1/fps).

**Validates: Requirements 3.3**

### Property 5: Invalid buffer config defaults to safe values

*For any* buffer configuration where preloadFrames ≤ 0 or queueCapacity ≤ 0, the system shall use the default values (preloadFrames=5, queueCapacity=10).

**Validates: Requirements 4.3**

## Error Handling

| Scenario | Behavior |
|----------|----------|
| 预加载视频文件打开失败 | PreloadWorker 设置 failed 状态，PlaybackController 继续当前播放，通过 Python 接口返回错误码 |
| 解码线程异常退出 | 渲染线程检测到队列不再被填充，使用 lastFrame_ 保持画面，尝试重启解码线程 |
| 帧队列满时 push | DecodeWorker 阻塞等待，直到渲染线程消费帧或收到 shutdown 信号 |
| 帧队列空时 pop | 渲染线程使用缓存的 lastFrame_，不阻塞 |
| 预加载过程中收到新请求 | 取消当前预加载，开始新的预加载 |
| 内存不足（大分辨率视频） | 限制队列容量，单帧大小 = width × height × 4 bytes |

## Testing Strategy

### Property-Based Testing

使用 Rapidcheck 配合 Google Test，每个 property test 运行最少 100 次迭代。

测试标注格式: `// Feature: video-transition-buffer, Property N: <property text>`

重点测试：
- FrameQueue 的并发安全性和容量约束
- PreloadWorker 的就绪信号正确性
- ConfigManager 对无效缓冲配置的处理

### Unit Tests

- **FrameQueue**: 单线程 push/pop 顺序、满/空边界、shutdown 行为
- **PreloadWorker**: 有效/无效文件路径、取消操作
- **ConfigManager**: buffer 配置解析、默认值、无效值处理
- **PlaybackController**: 状态切换时的帧连续性

### Integration Tests

- 多线程压力测试：快速连续发送多个 play 请求
- 切换延迟测量：验证从请求到首帧显示的时间
- 内存使用验证：确认队列不会无限增长
