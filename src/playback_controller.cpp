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

    // Initialize buffered playback components
    frameQueue_ = std::make_unique<FrameQueue>(config.buffer.queueCapacity);
    decodeWorker_ = std::make_unique<DecodeWorker>();
    preloadWorker_ = std::make_unique<PreloadWorker>(config.buffer.preloadFrames);
    defaultPreloader_ = std::make_unique<PreloadWorker>(config.buffer.preloadFrames);

    running_ = true;
    return true;
}

void PlaybackController::shutdown() {
    running_ = false;

    // Stop buffered playback components
    if (decodeWorker_) {
        decodeWorker_->stop();
    }
    if (preloadWorker_) {
        preloadWorker_->cancel();
    }
    if (defaultPreloader_) {
        defaultPreloader_->cancel();
    }
    if (frameQueue_) {
        frameQueue_->shutdown();
    }

    // Join ping-pong cache thread if running
    if (pingPongCacheThread_.joinable()) {
        pingPongCacheThread_.join();
    }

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

    // Start the decode worker to fill the frame queue from the default video
    decodeWorker_->setLooping(true);
    decodeWorker_->start(defaultVideoDecoder_.get(), frameQueue_.get());

    state_ = PlaybackState::PlayingDefault;
    lastFrameTime_ = std::chrono::steady_clock::now();
    defaultVideoAtEnd_ = false;
    waitPreloadStarted_ = false;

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

        case PlaybackState::WaitingForPreload:
            handleWaitingForPreload();
            break;

        case PlaybackState::WaitingForDefault:
            handleWaitingForDefault();
            break;
        }
    }
}

PlaybackState PlaybackController::getState() const {
    return state_;
}

// --- State Handlers ---

void PlaybackController::handleDefaultPlayback() {
    // Check if a loop just completed (for wait mode)
    if (decodeWorker_->didLoopComplete()) {
        defaultVideoAtEnd_ = true;
    }

    // In wait mode, start preloading the next video as soon as we have a pending request
    // so that frames are ready by the time the current loop ends
    if (transitionMode_ == TransitionMode::WaitForEnd && hasPendingRequest() && !waitPreloadStarted_) {
        lockMutex();
        if (pendingRequest_.has_value()) {
            preloadWorker_->startPreload(pendingRequest_->videoPath);
            waitPreloadStarted_ = true;
            // Disable looping so decode worker stops at end of current loop
            // instead of seeking back to frame 0 and pushing new-loop frames
            decodeWorker_->setLooping(false);
        }
        unlockMutex();
    }

    // Check for pending play requests - transition when loop ends
    if (hasPendingRequest() && shouldTransitionNow()) {
        // In wait mode with early preloading: only transition after queue is drained
        // to ensure we render all tail frames of the current loop
        if (waitPreloadStarted_ && !frameQueue_->empty()) {
            // Don't transition yet — fall through to drain the queue below
        } else {
            auto req = takePendingRequest();
            if (req) {
                defaultVideoAtEnd_ = false;
                preloadingRequest_ = *req;
                decodeWorker_->stop();
                videoDecoder_->close();
                if (waitPreloadStarted_) {
                    // Preload already in progress (started early), just wait for it
                    state_ = PlaybackState::WaitingForPreload;
                    waitPreloadStarted_ = false;
                } else {
                    // Start preload now (immediate mode)
                    preloadWorker_->startPreload(req->videoPath);
                    state_ = PlaybackState::WaitingForPreload;
                }
                return;
            }
        }
    }

    // If we've started preloading and the loop completed, the decode worker has
    // stopped producing frames (looping was disabled). Continue draining the queue
    // to render all remaining tail frames, then hold the true last frame.
    if (waitPreloadStarted_ && defaultVideoAtEnd_) {
        // Keep popping remaining frames from queue (tail of current loop)
        DecodedFrame frame;
        if (frameQueue_->pop(frame)) {
            lastFrame_ = std::move(frame);
        }
        // Render current lastFrame_ (either freshly popped or the true last frame)
        if (!lastFrame_.empty()) {
            int w = lastFrame_.width;
            int h = lastFrame_.height;
            renderer_->processFrame(lastFrame_.data.data(), w, h);
            window_->updateFrame(lastFrame_.data.data(), w, h);
        }
        sleepUntilNextFrame();
        return;
    }

    // Pop frame from queue instead of direct decode
    DecodedFrame frame;
    if (frameQueue_->pop(frame)) {
        lastFrame_ = std::move(frame);
    }
    // If queue is empty, use lastFrame_ (Requirement 2.3: hold last frame)

    if (lastFrame_.empty()) {
        // No frame available yet, wait briefly
#ifdef _WIN32
        Sleep(1);
#endif
        return;
    }

    int w = lastFrame_.width;
    int h = lastFrame_.height;

    // Apply chroma key
    renderer_->processFrame(lastFrame_.data.data(), w, h);

    // Update window
    window_->updateFrame(lastFrame_.data.data(), w, h);

    // Frame timing
    sleepUntilNextFrame();
}

void PlaybackController::handleCustomPlayback() {
    // Check if playback duration has elapsed
    auto now = std::chrono::steady_clock::now();
    double elapsed = std::chrono::duration<double>(now - customStartTime_).count();

    // Check if we've reached the point where ping-pong should start
    double loopsDuration = currentSchedule_.completeLoops * videoDecoder_->getDuration();

    // Start pre-caching ping-pong frames in background when approaching ping-pong start
    if (currentSchedule_.hasPingPong && !pingPongCacheReady_ && !pingPongCacheThread_.joinable()) {
        double timeUntilPingPong = loopsDuration - elapsed;
        // Start pre-caching 2 seconds before ping-pong (or immediately if less than 2s remain)
        if (timeUntilPingPong <= 2.0) {
            startPingPongCacheAsync();
        }
    }

    // Determine when the custom video's last loop should end
    double endTime = currentSchedule_.hasPingPong ? loopsDuration : currentSchedule_.totalDuration;

    // When approaching the end, disable looping to prevent next-loop frames in queue
    // and start preloading the default video for seamless return
    if (!customEndApproaching_ && (endTime - elapsed) <= 1.0) {
        decodeWorker_->setLooping(false);
        customEndApproaching_ = true;
        // Start preloading default video for seamless resume
        if (!defaultPreloader_->isReady() && !defaultPreloader_->hasFailed()) {
            const auto& config = configManager_->getConfig();
            if (!config.defaultVideoPath.empty()) {
                defaultPreloader_->startPreload(config.defaultVideoPath);
            }
        }
    }

    // Check if it's time to transition (ping-pong or resume default)
    if (elapsed >= endTime) {
        // Drain remaining frames from queue before transitioning
        // (decode worker stopped looping, so these are all tail frames)
        DecodedFrame frame;
        while (frameQueue_->pop(frame)) {
            lastFrame_ = std::move(frame);
        }

        if (currentSchedule_.hasPingPong) {
            // Wait for ping-pong cache if it's still building
            if (pingPongCacheThread_.joinable()) {
                pingPongCacheThread_.join();
            }
            customEndApproaching_ = false;
            startPingPong();
        } else {
            // Custom playback complete, resume default
            customEndApproaching_ = false;
            resumeDefaultPlayback();
        }
        return;
    }

    // Check for immediate transition requests during custom playback
    if (hasPendingRequest() && shouldTransitionNow()) {
        auto req = takePendingRequest();
        if (req) {
            // Only stop audio if new request specifies a new audio path
            if (!req->audioPath.empty()) {
                stopAudio();
            }
            startCustomVideo(*req);
            return;
        }
    }

    // Pop frame from queue instead of direct decode
    DecodedFrame frame;
    if (frameQueue_->pop(frame)) {
        lastFrame_ = std::move(frame);
    }
    // If queue is empty, use lastFrame_ (Requirement 2.3)

    if (lastFrame_.empty()) {
#ifdef _WIN32
        Sleep(1);
#endif
        return;
    }

    int w = lastFrame_.width;
    int h = lastFrame_.height;

    // Apply chroma key
    renderer_->processFrame(lastFrame_.data.data(), w, h);

    // Update window
    window_->updateFrame(lastFrame_.data.data(), w, h);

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
        // Ping-pong complete - resume default
        // Audio continues independently - not stopped here
        pingPongFrameCache_.clear();
        pingPongFrameCache_.shrink_to_fit();
        resumeDefaultPlayback();
        return;
    }

    // Check for immediate transition requests during ping-pong
    if (hasPendingRequest() && shouldTransitionNow()) {
        auto req = takePendingRequest();
        if (req) {
            // Only stop audio if new request specifies a new audio path
            if (!req->audioPath.empty()) {
                stopAudio();
            }
            pingPongFrameCache_.clear();
            pingPongFrameCache_.shrink_to_fit();
            startCustomVideo(*req);
            return;
        }
    }

    // Start preloading default video when ping-pong is nearing completion (Requirement 3.2)
    size_t framesRemaining = pingPongFrames_.size() - pingPongFrameIndex_;
    if (framesRemaining <= 10 && !defaultPreloader_->isReady() && !defaultPreloader_->hasFailed()) {
        const auto& config = configManager_->getConfig();
        if (!config.defaultVideoPath.empty()) {
            defaultPreloader_->startPreload(config.defaultVideoPath);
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

    // Feed audio if still active
    if (audioActive_) {
        feedAudio();
    }

    pingPongFrameIndex_++;

    // Frame timing
    sleepUntilNextFrame();
}

void PlaybackController::handleWaitingForPreload() {
    // Continue rendering last frame while waiting (Requirement 1.2)
    if (!lastFrame_.empty()) {
        int w = lastFrame_.width;
        int h = lastFrame_.height;
        renderer_->processFrame(lastFrame_.data.data(), w, h);
        window_->updateFrame(lastFrame_.data.data(), w, h);
    }

    // Check if preload is ready
    if (preloadWorker_->isReady()) {
        if (preloadWorker_->hasFailed()) {
            // Preload failed - report error and stay with current content (Requirement 1.4)
            PreloadResult result = preloadWorker_->takeResult();
            std::cerr << "Preload failed: " << result.errorMessage << std::endl;
            // Return to previous state (default playback)
            state_ = PlaybackState::PlayingDefault;
            return;
        }

        // Preload succeeded - transfer to buffered playback
        PreloadResult result = preloadWorker_->takeResult();

        // Stop current decode worker
        decodeWorker_->stop();

        // Reset the frame queue (re-create since shutdown was called by stop)
        const auto& config = configManager_->getConfig();
        frameQueue_ = std::make_unique<FrameQueue>(config.buffer.queueCapacity);

        // Transfer pre-decoded frames into the queue
        for (auto& frame : result.frames) {
            frameQueue_->push(std::move(frame));
        }

        // Transfer the opened decoder to our videoDecoder_
        videoDecoder_ = std::move(result.decoder);

        // Update frame timing
        if (result.fps > 0) {
            frameDuration_ = 1.0 / result.fps;
        }

        // Resize frame buffer for new video dimensions
        frameBuffer_.resize(static_cast<size_t>(result.width) * result.height * 4);

        // Calculate playback schedule
        double videoDuration = videoDecoder_->getDuration();
        currentSchedule_ = PlaybackScheduleCalculator::calculate(
            videoDuration, preloadingRequest_.durationSeconds, result.fps);

        // Reset loop tracking
        currentLoop_ = 0;
        customStartTime_ = std::chrono::steady_clock::now();

        // Start decode worker with the new decoder
        // Loop the video since duration may exceed video length (completeLoops > 1)
        decodeWorker_->setLooping(true);
        decodeWorker_->start(videoDecoder_.get(), frameQueue_.get());

        // Start audio only if a new audio path is specified
        if (!preloadingRequest_.audioPath.empty()) {
            stopAudio();  // Stop previous audio before starting new one
            startAudio(preloadingRequest_.audioPath);
        }
        // If audioPath is empty, current audio continues playing

        state_ = PlaybackState::PlayingCustom;
        customEndApproaching_ = false;
        lastFrameTime_ = std::chrono::steady_clock::now();
        return;
    }

    // Check for new requests that override the current preload
    if (hasPendingRequest()) {
        auto req = takePendingRequest();
        if (req) {
            preloadWorker_->cancel();
            startCustomVideo(*req);
            return;
        }
    }

    sleepUntilNextFrame();
}

void PlaybackController::handleWaitingForDefault() {
    // Continue rendering last frame while waiting
    if (!lastFrame_.empty()) {
        int w = lastFrame_.width;
        int h = lastFrame_.height;
        renderer_->processFrame(lastFrame_.data.data(), w, h);
        window_->updateFrame(lastFrame_.data.data(), w, h);
    }

    // Check if default preload is ready
    if (defaultPreloader_->isReady()) {
        if (defaultPreloader_->hasFailed()) {
            // Fallback: open default video synchronously
            PreloadResult result = defaultPreloader_->takeResult();
            std::cerr << "Default preload failed: " << result.errorMessage << std::endl;

            // Fall back to synchronous open
            const auto& config = configManager_->getConfig();
            if (!defaultVideoDecoder_->isOpen()) {
                defaultVideoDecoder_->open(config.defaultVideoPath);
            }
            if (defaultVideoDecoder_->isOpen()) {
                defaultVideoDecoder_->seekToFrame(0);
                double fps = defaultVideoDecoder_->getFrameRate();
                if (fps > 0) frameDuration_ = 1.0 / fps;

                int w = defaultVideoDecoder_->getWidth();
                int h = defaultVideoDecoder_->getHeight();
                frameBuffer_.resize(static_cast<size_t>(w) * h * 4);

                frameQueue_ = std::make_unique<FrameQueue>(config.buffer.queueCapacity);
                decodeWorker_->setLooping(true);
                decodeWorker_->start(defaultVideoDecoder_.get(), frameQueue_.get());

                state_ = PlaybackState::PlayingDefault;
            } else {
                state_ = PlaybackState::Idle;
            }
            lastFrameTime_ = std::chrono::steady_clock::now();
            return;
        }

        // Preload succeeded
        PreloadResult result = defaultPreloader_->takeResult();

        // Stop current decode worker
        decodeWorker_->stop();

        // Reset the frame queue
        const auto& config = configManager_->getConfig();
        frameQueue_ = std::make_unique<FrameQueue>(config.buffer.queueCapacity);

        // Transfer pre-decoded frames into the queue (Requirement 3.2)
        for (auto& frame : result.frames) {
            frameQueue_->push(std::move(frame));
        }

        // Transfer the opened decoder
        defaultVideoDecoder_ = std::move(result.decoder);

        // Update frame timing
        if (result.fps > 0) {
            frameDuration_ = 1.0 / result.fps;
        }

        int w = defaultVideoDecoder_->getWidth();
        int h = defaultVideoDecoder_->getHeight();
        frameBuffer_.resize(static_cast<size_t>(w) * h * 4);

        // Start decode worker with default decoder (looping)
        decodeWorker_->setLooping(true);
        decodeWorker_->start(defaultVideoDecoder_.get(), frameQueue_.get());

        state_ = PlaybackState::PlayingDefault;
        lastFrameTime_ = std::chrono::steady_clock::now();
        return;
    }

    // Check for new play requests while waiting for default
    if (hasPendingRequest()) {
        auto req = takePendingRequest();
        if (req) {
            defaultPreloader_->cancel();
            startCustomVideo(*req);
            return;
        }
    }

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
    // Store the request for use when preload completes
    preloadingRequest_ = request;

    // Clean up any in-progress ping-pong cache thread
    if (pingPongCacheThread_.joinable()) {
        pingPongCacheThread_.join();
    }
    pingPongCacheReady_ = false;

    // Stop current decode worker before preloading
    decodeWorker_->stop();

    // Close previous custom video if any
    videoDecoder_->close();

    // Launch PreloadWorker instead of synchronous open (Requirement 1.1)
    preloadWorker_->startPreload(request.videoPath);

    state_ = PlaybackState::WaitingForPreload;
}

void PlaybackController::startPingPong() {
    // Stop the decode worker since ping-pong uses cached frames
    decodeWorker_->stop();

    // Check if ping-pong cache was pre-built in background
    if (pingPongCacheReady_) {
        // Cache already prepared — start immediately
        pingPongFrameIndex_ = 0;
        pingPongStartTime_ = std::chrono::steady_clock::now();
        state_ = PlaybackState::PingPong;
        return;
    }

    // Fallback: build cache synchronously (shouldn't happen if pre-caching worked)
    buildPingPongCache();

    pingPongFrameIndex_ = 0;
    pingPongStartTime_ = std::chrono::steady_clock::now();
    state_ = PlaybackState::PingPong;
}

void PlaybackController::buildPingPongCache() {
    // Generate the ping-pong frame sequence
    double fps = videoDecoder_->getFrameRate();
    pingPongFrames_ = PlaybackScheduleCalculator::generatePingPongFrameSequence(
        currentSchedule_.pingPongDuration, fps);

    // Pre-decode only the frames needed for the reverse portion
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

    pingPongCacheReady_ = true;
}

void PlaybackController::startPingPongCacheAsync() {
    // Use a separate VideoDecoder instance to build the cache in background
    // so the main decode worker can continue feeding the frame queue
    pingPongCacheReady_ = false;

    // Generate the ping-pong frame sequence (lightweight, can do on main thread)
    double fps = videoDecoder_->getFrameRate();
    pingPongFrames_ = PlaybackScheduleCalculator::generatePingPongFrameSequence(
        currentSchedule_.pingPongDuration, fps);

    int64_t maxFrame = 0;
    for (int64_t f : pingPongFrames_) {
        if (f > maxFrame) maxFrame = f;
    }

    // Get video info for the background thread
    std::string videoPath = preloadingRequest_.videoPath;
    int w = videoDecoder_->getWidth();
    int h = videoDecoder_->getHeight();
    size_t frameSize = static_cast<size_t>(w) * h * 4;

    pingPongCacheThread_ = std::thread([this, videoPath, w, h, frameSize, maxFrame]() {
        // Open a separate decoder for caching
        auto cacheDecoder = std::make_unique<VideoDecoder>();
        if (!cacheDecoder->open(videoPath)) {
            // Failed — fallback will happen synchronously in startPingPong
            return;
        }

        std::vector<std::vector<uint8_t>> cache(maxFrame + 1);
        for (int64_t i = 0; i <= maxFrame; ++i) {
            cache[i].resize(frameSize);
            if (!cacheDecoder->getNextFrame(cache[i].data(), w, h)) {
                std::fill(cache[i].begin(), cache[i].end(), 0);
            }
        }

        cacheDecoder->close();

        // Transfer cache to the controller
        pingPongFrameCache_ = std::move(cache);
        pingPongCacheReady_.store(true);
    });
}

void PlaybackController::resumeDefaultPlayback() {
    // Stop the decode worker first (it may still be running with the custom decoder)
    decodeWorker_->stop();

    // Close custom video decoder
    videoDecoder_->close();

    // Audio continues independently - not stopped on video transition

    // Check if default preloader has a result ready (Requirement 3.2)
    if (defaultPreloader_->isReady() && !defaultPreloader_->hasFailed()) {
        PreloadResult result = defaultPreloader_->takeResult();

        // Verify the result actually has a valid decoder (may have been taken already)
        if (result.decoder) {
            // Reset the frame queue
            const auto& config = configManager_->getConfig();
            frameQueue_ = std::make_unique<FrameQueue>(config.buffer.queueCapacity);

            // Transfer pre-decoded frames into the queue
            for (auto& frame : result.frames) {
                frameQueue_->push(std::move(frame));
            }

            // Transfer the opened decoder
            defaultVideoDecoder_ = std::move(result.decoder);

            double fps = defaultVideoDecoder_->getFrameRate();
            if (fps > 0) frameDuration_ = 1.0 / fps;

            int w = defaultVideoDecoder_->getWidth();
            int h = defaultVideoDecoder_->getHeight();
            frameBuffer_.resize(static_cast<size_t>(w) * h * 4);

            // Start decode worker with default decoder (looping)
            decodeWorker_->setLooping(true);
            decodeWorker_->start(defaultVideoDecoder_.get(), frameQueue_.get());

            state_ = PlaybackState::PlayingDefault;
            lastFrameTime_ = std::chrono::steady_clock::now();
            return;
        }
        // If decoder is null, result was already consumed — fall through
    }

    // If preloader is still working, enter waiting state
    if (!defaultPreloader_->isReady() && !defaultPreloader_->hasFailed()) {
        // Check if we already started preloading
        const auto& config = configManager_->getConfig();
        if (!config.defaultVideoPath.empty()) {
            // Start preloading if not already started
            defaultPreloader_->startPreload(config.defaultVideoPath);
        }
        state_ = PlaybackState::WaitingForDefault;
        lastFrameTime_ = std::chrono::steady_clock::now();
        return;
    }

    // Fallback: synchronous open
    if (!defaultVideoDecoder_->isOpen()) {
        const auto& config = configManager_->getConfig();
        if (!config.defaultVideoPath.empty()) {
            defaultVideoDecoder_->open(config.defaultVideoPath);
        }
    }

    if (defaultVideoDecoder_->isOpen()) {
        defaultVideoDecoder_->seekToFrame(0);

        double fps = defaultVideoDecoder_->getFrameRate();
        if (fps > 0) frameDuration_ = 1.0 / fps;

        int w = defaultVideoDecoder_->getWidth();
        int h = defaultVideoDecoder_->getHeight();
        frameBuffer_.resize(static_cast<size_t>(w) * h * 4);

        // Reset the frame queue and start decode worker
        const auto& config = configManager_->getConfig();
        frameQueue_ = std::make_unique<FrameQueue>(config.buffer.queueCapacity);
        decodeWorker_->setLooping(true);
        decodeWorker_->start(defaultVideoDecoder_.get(), frameQueue_.get());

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
        // Audio ended naturally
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
