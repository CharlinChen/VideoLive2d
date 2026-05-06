#include "chroma_player/playback_controller.h"

#include <iostream>
#include <cmath>
#include <cstring>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#endif

namespace chroma_player {

PlaybackController::PlaybackController() {
#ifdef _WIN32
    InitializeCriticalSection(&requestCs_);
    csInitialized_ = true;
#endif
}

PlaybackController::~PlaybackController() {
    shutdown();
#ifdef _WIN32
    if (csInitialized_) {
        DeleteCriticalSection(&requestCs_);
        csInitialized_ = false;
    }
#endif
}

void PlaybackController::lockMutex() {
#ifdef _WIN32
    if (csInitialized_) EnterCriticalSection(&requestCs_);
#endif
}

void PlaybackController::unlockMutex() {
#ifdef _WIN32
    if (csInitialized_) LeaveCriticalSection(&requestCs_);
#endif
}

bool PlaybackController::initialize(const std::string& configPath) {
    // Load configuration
    configManager_ = std::make_unique<ConfigManager>();
    configManager_->load(configPath); // Uses defaults if file missing/malformed

    const auto& config = configManager_->getConfig();
    transitionMode_ = config.transitionMode;

    // Initialize chroma key renderer
    renderer_ = std::make_unique<ChromaKeyRenderer>();
    renderer_->setConfig(config.chromaKey);

    // Initialize layered window
    window_ = std::make_unique<LayeredWindow>();
    if (!window_->create(config.windowWidth, config.windowHeight)) {
        std::cerr << "Failed to create layered window" << std::endl;
        return false;
    }
    window_->setPosition(config.windowX, config.windowY);

    // Initialize audio player (16-bit stereo 44100Hz)
    audioPlayer_ = std::make_unique<AudioPlayer>();
    audioPlayer_->initialize(44100, 2, 16);

    // Initialize video decoders
    videoDecoder_ = std::make_unique<VideoDecoder>();
    defaultVideoDecoder_ = std::make_unique<VideoDecoder>();

    // Initialize audio decoder
    audioDecoder_ = std::make_unique<AudioDecoder>();

    // Allocate audio buffer
    audioBuffer_.resize(AUDIO_BUFFER_SIZE);

    running_ = true;
    return true;
}

void PlaybackController::shutdown() {
    running_ = false;

    stopAudio();

    if (videoDecoder_) {
        videoDecoder_->close();
    }
    if (defaultVideoDecoder_) {
        defaultVideoDecoder_->close();
    }
    if (audioDecoder_) {
        audioDecoder_->close();
    }
    if (audioPlayer_) {
        audioPlayer_->shutdown();
    }
    if (window_) {
        window_->destroy();
    }
}

void PlaybackController::startDefaultPlayback() {
    if (!configManager_) return;

    const auto& config = configManager_->getConfig();

    if (config.defaultVideoPath.empty()) {
        std::cerr << "No default video path configured" << std::endl;
        state_ = PlaybackState::Idle;
        return;
    }

    std::cout << "Opening default video: " << config.defaultVideoPath << std::endl;

    if (!defaultVideoDecoder_->open(config.defaultVideoPath)) {
        std::cerr << "Failed to open default video: " << config.defaultVideoPath << std::endl;
        state_ = PlaybackState::Idle;
        return;
    }

    std::cout << "Video opened successfully!" << std::endl;
    std::cout << "  Dimensions: " << defaultVideoDecoder_->getWidth() << "x" << defaultVideoDecoder_->getHeight() << std::endl;
    std::cout << "  FPS: " << defaultVideoDecoder_->getFrameRate() << std::endl;
    std::cout << "  Duration: " << defaultVideoDecoder_->getDuration() << " seconds" << std::endl;

    // Set frame timing based on default video fps
    double fps = defaultVideoDecoder_->getFrameRate();
    if (fps > 0) {
        frameDuration_ = 1.0 / fps;
    }

    // Allocate frame buffer for default video dimensions
    int w = defaultVideoDecoder_->getWidth();
    int h = defaultVideoDecoder_->getHeight();
    frameBuffer_.resize(static_cast<size_t>(w) * h * 4);

    state_ = PlaybackState::PlayingDefault;
    lastFrameTime_ = std::chrono::steady_clock::now();
    defaultVideoAtEnd_ = false;
    
    std::cout << "Starting playback loop..." << std::endl;
}

int PlaybackController::playCustom(const std::string& videoPath,
                                   const std::string& audioPath,
                                   double duration) {
    if (videoPath.empty()) {
        return -1; // Invalid video path
    }

    if (duration <= 0.0) {
        return -2; // Invalid duration
    }

    PlayRequest request;
    request.videoPath = videoPath;
    request.audioPath = audioPath;
    request.durationSeconds = duration;

    lockMutex();
    pendingRequest_ = request;
    unlockMutex();

    return 0;
}

void PlaybackController::runLoop() {
    while (running_) {
        // Process Windows messages
#ifdef _WIN32
        MSG msg;
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running_ = false;
                return;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
#endif

        switch (state_) {
        case PlaybackState::Idle:
            // Check for pending requests even in idle
            if (hasPendingRequest()) {
                auto req = takePendingRequest();
                if (req) {
                    startCustomVideo(*req);
                }
            }
#ifdef _WIN32
            Sleep(16);
#endif
            break;

        case PlaybackState::PlayingDefault:
            handleDefaultPlayback();
            break;

        case PlaybackState::PlayingCustom:
            handleCustomPlayback();
            break;

        case PlaybackState::PingPong:
            handlePingPongPlayback();
            break;
        }
    }
}

PlaybackState PlaybackController::getState() const {
    return state_;
}


// --- State Handlers ---

void PlaybackController::handleDefaultPlayback() {
    // Check for pending play requests
    if (hasPendingRequest() && shouldTransitionNow()) {
        auto req = takePendingRequest();
        if (req) {
            startCustomVideo(*req);
            return;
        }
    }

    // Decode and render next frame from default video
    int w = defaultVideoDecoder_->getWidth();
    int h = defaultVideoDecoder_->getHeight();

    if (!defaultVideoDecoder_->getNextFrame(frameBuffer_.data(), w, h)) {
        // End of video - loop from beginning (Requirement 3.2)
        defaultVideoDecoder_->seekToFrame(0);
        if (!defaultVideoDecoder_->getNextFrame(frameBuffer_.data(), w, h)) {
            // Can't decode at all, go idle
            state_ = PlaybackState::Idle;
            return;
        }
        defaultVideoAtEnd_ = true;
    } else {
        defaultVideoAtEnd_ = false;
    }

    // Apply chroma key
    renderer_->processFrame(frameBuffer_.data(), w, h);

    // Update window
    window_->updateFrame(frameBuffer_.data(), w, h);

    // Frame timing
    sleepUntilNextFrame();
}

void PlaybackController::handleCustomPlayback() {
    // Check if playback duration has elapsed
    auto now = std::chrono::steady_clock::now();
    double elapsed = std::chrono::duration<double>(now - customStartTime_).count();

    // Check if we've reached the point where ping-pong should start
    double loopsDuration = currentSchedule_.completeLoops * videoDecoder_->getDuration();

    if (currentSchedule_.hasPingPong && elapsed >= loopsDuration) {
        // Time to start ping-pong
        startPingPong();
        return;
    }

    // Check if total duration elapsed (no ping-pong case)
    if (!currentSchedule_.hasPingPong && elapsed >= currentSchedule_.totalDuration) {
        // Custom playback complete, resume default
        resumeDefaultPlayback();
        return;
    }

    // Check for immediate transition requests during custom playback
    if (hasPendingRequest() && shouldTransitionNow()) {
        auto req = takePendingRequest();
        if (req) {
            stopAudio();
            startCustomVideo(*req);
            return;
        }
    }

    // Decode next frame
    int w = videoDecoder_->getWidth();
    int h = videoDecoder_->getHeight();

    if (!videoDecoder_->getNextFrame(frameBuffer_.data(), w, h)) {
        // End of video - loop if we still have loops remaining
        currentLoop_++;
        if (currentLoop_ < currentSchedule_.completeLoops) {
            videoDecoder_->seekToFrame(0);
            if (!videoDecoder_->getNextFrame(frameBuffer_.data(), w, h)) {
                resumeDefaultPlayback();
                return;
            }
        } else if (currentSchedule_.hasPingPong) {
            startPingPong();
            return;
        } else {
            resumeDefaultPlayback();
            return;
        }
    }

    // Apply chroma key
    renderer_->processFrame(frameBuffer_.data(), w, h);

    // Update window
    window_->updateFrame(frameBuffer_.data(), w, h);

    // Feed audio if active
    if (audioActive_) {
        feedAudio();
    }

    // Frame timing
    sleepUntilNextFrame();
}

void PlaybackController::handlePingPongPlayback() {
    // Check if we've gone through all ping-pong frames
    if (pingPongFrameIndex_ >= pingPongFrames_.size()) {
        // Ping-pong complete (Requirement 7.5: resume default)
        stopAudio();
        pingPongFrameCache_.clear();
        pingPongFrameCache_.shrink_to_fit();  // Actually free memory
        resumeDefaultPlayback();
        return;
    }

    // Check for immediate transition requests during ping-pong
    if (hasPendingRequest() && shouldTransitionNow()) {
        auto req = takePendingRequest();
        if (req) {
            stopAudio();
            pingPongFrameCache_.clear();
            pingPongFrameCache_.shrink_to_fit();
            startCustomVideo(*req);
            return;
        }
    }

    // Read frame from cache using the frame index
    int w = videoDecoder_->getWidth();
    int h = videoDecoder_->getHeight();
    int64_t targetFrame = pingPongFrames_[pingPongFrameIndex_];

    if (targetFrame >= 0 && targetFrame < static_cast<int64_t>(pingPongFrameCache_.size())) {
        std::memcpy(frameBuffer_.data(), pingPongFrameCache_[targetFrame].data(),
                    pingPongFrameCache_[targetFrame].size());
    }

    // Apply chroma key
    renderer_->processFrame(frameBuffer_.data(), w, h);

    // Update window
    window_->updateFrame(frameBuffer_.data(), w, h);

    // Feed audio if still active (Requirement 8.3: continue audio during ping-pong)
    if (audioActive_) {
        feedAudio();
    }

    pingPongFrameIndex_++;

    // Frame timing
    sleepUntilNextFrame();
}


// --- Transition Handling ---

bool PlaybackController::hasPendingRequest() {
    lockMutex();
    bool has = pendingRequest_.has_value();
    unlockMutex();
    return has;
}

std::optional<PlayRequest> PlaybackController::takePendingRequest() {
    lockMutex();
    auto req = pendingRequest_;
    pendingRequest_.reset();
    unlockMutex();
    return req;
}

bool PlaybackController::shouldTransitionNow() {
    if (transitionMode_ == TransitionMode::Immediate) {
        return true;
    }

    // WaitForEnd mode: only transition at end of current loop
    if (state_ == PlaybackState::PlayingDefault) {
        return defaultVideoAtEnd_;
    }

    // For custom/ping-pong in wait mode, don't interrupt
    return false;
}

void PlaybackController::startCustomVideo(const PlayRequest& request) {
    // Close previous custom video if any
    videoDecoder_->close();

    // Try to open the new video
    if (!videoDecoder_->open(request.videoPath)) {
        std::cerr << "Failed to open video: " << request.videoPath << std::endl;
        // Stay in current state (Requirement 4.3)
        return;
    }

    // Calculate playback schedule
    double videoDuration = videoDecoder_->getDuration();
    double fps = videoDecoder_->getFrameRate();

    if (fps > 0) {
        frameDuration_ = 1.0 / fps;
    }

    currentSchedule_ = PlaybackScheduleCalculator::calculate(
        videoDuration, request.durationSeconds, fps);

    // Allocate frame buffer for new video dimensions
    int w = videoDecoder_->getWidth();
    int h = videoDecoder_->getHeight();
    frameBuffer_.resize(static_cast<size_t>(w) * h * 4);

    // Reset loop tracking
    currentLoop_ = 0;
    customStartTime_ = std::chrono::steady_clock::now();

    // Start audio if provided (Requirement 8.1)
    if (!request.audioPath.empty()) {
        startAudio(request.audioPath);
    }

    state_ = PlaybackState::PlayingCustom;
    lastFrameTime_ = std::chrono::steady_clock::now();
}

void PlaybackController::startPingPong() {
    // Generate the ping-pong frame sequence
    double fps = videoDecoder_->getFrameRate();
    pingPongFrames_ = PlaybackScheduleCalculator::generatePingPongFrameSequence(
        currentSchedule_.pingPongDuration, fps);

    // Pre-decode only the frames needed for the reverse portion
    // The forward portion plays normally, reverse portion uses cache
    int w = videoDecoder_->getWidth();
    int h = videoDecoder_->getHeight();
    size_t frameSize = static_cast<size_t>(w) * h * 4;

    // Find the peak frame (midpoint where forward ends and reverse begins)
    int64_t maxFrame = 0;
    for (int64_t f : pingPongFrames_) {
        if (f > maxFrame) maxFrame = f;
    }

    // Decode frames 0 to maxFrame sequentially and store in cache
    videoDecoder_->seekToFrame(0);
    pingPongFrameCache_.resize(maxFrame + 1);
    for (int64_t i = 0; i <= maxFrame; ++i) {
        pingPongFrameCache_[i].resize(frameSize);
        if (!videoDecoder_->getNextFrame(pingPongFrameCache_[i].data(), w, h)) {
            std::fill(pingPongFrameCache_[i].begin(), pingPongFrameCache_[i].end(), 0);
        }
    }

    pingPongFrameIndex_ = 0;
    pingPongStartTime_ = std::chrono::steady_clock::now();

    state_ = PlaybackState::PingPong;
}

void PlaybackController::resumeDefaultPlayback() {
    // Close custom video decoder
    videoDecoder_->close();

    // Stop audio (default video plays without audio - Requirement 8.4)
    stopAudio();

    // Check if default video is still open
    if (!defaultVideoDecoder_->isOpen()) {
        const auto& config = configManager_->getConfig();
        if (!config.defaultVideoPath.empty()) {
            defaultVideoDecoder_->open(config.defaultVideoPath);
        }
    }

    if (defaultVideoDecoder_->isOpen()) {
        // Seek to beginning for clean restart
        defaultVideoDecoder_->seekToFrame(0);

        double fps = defaultVideoDecoder_->getFrameRate();
        if (fps > 0) {
            frameDuration_ = 1.0 / fps;
        }

        int w = defaultVideoDecoder_->getWidth();
        int h = defaultVideoDecoder_->getHeight();
        frameBuffer_.resize(static_cast<size_t>(w) * h * 4);

        state_ = PlaybackState::PlayingDefault;
    } else {
        state_ = PlaybackState::Idle;
    }

    lastFrameTime_ = std::chrono::steady_clock::now();
}

// --- Audio Helpers ---

void PlaybackController::startAudio(const std::string& audioPath) {
    audioDecoder_->close();

    if (!audioDecoder_->open(audioPath)) {
        std::cerr << "Warning: Failed to open audio: " << audioPath << std::endl;
        audioActive_ = false;
        return;
    }

    // Pre-fill audio buffer and submit
    int bytesRead = audioDecoder_->readSamples(audioBuffer_.data(), AUDIO_BUFFER_SIZE);
    if (bytesRead > 0) {
        audioPlayer_->submitBuffer(audioBuffer_.data(), bytesRead);
    }

    audioPlayer_->play();
    audioActive_ = true;
}

void PlaybackController::stopAudio() {
    if (audioActive_) {
        audioPlayer_->stop();
        audioDecoder_->close();
        audioActive_ = false;
    }
}

void PlaybackController::feedAudio() {
    if (!audioActive_ || !audioDecoder_->isOpen()) {
        return;
    }

    // Read more audio samples and submit to player
    int bytesRead = audioDecoder_->readSamples(audioBuffer_.data(), AUDIO_BUFFER_SIZE);
    if (bytesRead > 0) {
        audioPlayer_->submitBuffer(audioBuffer_.data(), bytesRead);
    } else {
        // Audio ended naturally (Requirement 8.2: stop without looping)
        audioActive_ = false;
    }
}

// --- Frame Timing ---

void PlaybackController::sleepUntilNextFrame() {
    auto now = std::chrono::steady_clock::now();
    double elapsed = std::chrono::duration<double>(now - lastFrameTime_).count();
    double sleepTime = frameDuration_ - elapsed;

    if (sleepTime > 0.001) {
#ifdef _WIN32
        Sleep(static_cast<DWORD>(sleepTime * 1000.0));
#endif
    }

    lastFrameTime_ = std::chrono::steady_clock::now();
}

} // namespace chroma_player
