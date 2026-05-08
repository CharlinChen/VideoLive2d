#pragma once

#include <string>
#include <memory>
#include <optional>
#include <atomic>
#include <vector>
#include <chrono>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

#include "chroma_player/config_manager.h"
#include "chroma_player/video_decoder.h"
#include "chroma_player/audio_decoder.h"
#include "chroma_player/chroma_key_renderer.h"
#include "chroma_player/audio_player.h"
#include "chroma_player/layered_window.h"
#include "chroma_player/playback_schedule.h"
#include "chroma_player/frame_queue.h"
#include "chroma_player/decode_worker.h"
#include "chroma_player/preload_worker.h"

namespace chroma_player {

enum class PlaybackState {
    Idle,
    PlayingDefault,
    PlayingCustom,
    PingPong,
    WaitingForPreload,
    WaitingForDefault
};

struct PlayRequest {
    std::string videoPath;
    std::string audioPath;
    double durationSeconds = 0.0;
};

class PlaybackController {
public:
    PlaybackController();
    ~PlaybackController();

    bool initialize(const std::string& configPath);
    void shutdown();

    // Start playing default video
    void startDefaultPlayback();

    // Receive external play request; returns 0 on success, error code otherwise
    int playCustom(const std::string& videoPath,
                   const std::string& audioPath,
                   double duration);

    // Main loop (runs in dedicated thread)
    void runLoop();

    PlaybackState getState() const;

private:
    void handleDefaultPlayback();
    void handleCustomPlayback();
    void handlePingPongPlayback();
    void handleWaitingForPreload();
    void handleWaitingForDefault();

    // Transition handling
    bool hasPendingRequest();
    std::optional<PlayRequest> takePendingRequest();
    bool shouldTransitionNow();
    void startCustomVideo(const PlayRequest& request);
    void startPingPong();
    void buildPingPongCache();
    void startPingPongCacheAsync();
    void resumeDefaultPlayback();

    // Audio helpers
    void startAudio(const std::string& audioPath);
    void stopAudio();
    void feedAudio();

    // Frame timing
    void sleepUntilNextFrame();

    // Mutex helpers (Windows CRITICAL_SECTION based)
    void lockMutex();
    void unlockMutex();

    PlaybackState state_ = PlaybackState::Idle;
    std::atomic<bool> running_{false};

    std::unique_ptr<VideoDecoder> videoDecoder_;
    std::unique_ptr<VideoDecoder> defaultVideoDecoder_;
    std::unique_ptr<AudioDecoder> audioDecoder_;
    std::unique_ptr<ChromaKeyRenderer> renderer_;
    std::unique_ptr<AudioPlayer> audioPlayer_;
    std::unique_ptr<LayeredWindow> window_;
    std::unique_ptr<ConfigManager> configManager_;

    // Buffered playback components
    std::unique_ptr<FrameQueue> frameQueue_;
    std::unique_ptr<DecodeWorker> decodeWorker_;
    std::unique_ptr<PreloadWorker> preloadWorker_;
    std::unique_ptr<PreloadWorker> defaultPreloader_;

    // Last frame cache (displayed when queue is empty)
    DecodedFrame lastFrame_;

    // Frame buffer
    std::vector<uint8_t> frameBuffer_;

    // Custom playback tracking
    PlaybackSchedule currentSchedule_;
    int currentLoop_ = 0;
    double customElapsedTime_ = 0.0;
    std::chrono::steady_clock::time_point customStartTime_;
    bool customEndApproaching_ = false;

    // Ping-pong tracking
    std::vector<int64_t> pingPongFrames_;
    std::vector<std::vector<uint8_t>> pingPongFrameCache_;  // Pre-decoded frames
    size_t pingPongFrameIndex_ = 0;
    std::chrono::steady_clock::time_point pingPongStartTime_;

    // Ping-pong pre-caching
    std::thread pingPongCacheThread_;
    std::atomic<bool> pingPongCacheReady_{false};

    // Frame timing
    std::chrono::steady_clock::time_point lastFrameTime_;
    double frameDuration_ = 1.0 / 30.0; // seconds per frame

    // Default video loop tracking
    bool defaultVideoAtEnd_ = false;

    // Wait mode: preload started before loop end
    bool waitPreloadStarted_ = false;

    // Transition mode from config
    TransitionMode transitionMode_ = TransitionMode::Immediate;

    // Thread-safe request queue (Windows CRITICAL_SECTION)
#ifdef _WIN32
    CRITICAL_SECTION requestCs_;
    bool csInitialized_ = false;
#endif
    std::optional<PlayRequest> pendingRequest_;

    // Pending request stored during preload wait
    PlayRequest preloadingRequest_;

    // Audio state
    bool audioActive_ = false;
    static constexpr int AUDIO_BUFFER_SIZE = 16384;
    std::vector<uint8_t> audioBuffer_;
};

} // namespace chroma_player
