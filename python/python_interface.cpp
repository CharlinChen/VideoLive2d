#include <pybind11/pybind11.h>
#include <string>
#include <thread>
#include <atomic>
#include <memory>
#include <iostream>

#include "chroma_player/playback_controller.h"

namespace py = pybind11;

// Global state for the player instance
static std::unique_ptr<chroma_player::PlaybackController> g_controller;
static std::unique_ptr<std::thread> g_playerThread;
static std::atomic<bool> g_running{false};

// Error codes
static constexpr int ERR_ALREADY_RUNNING = -1;
static constexpr int ERR_INIT_FAILED = -2;
static constexpr int ERR_NOT_RUNNING = -3;
static constexpr int ERR_INVALID_VIDEO_PATH = -4;
static constexpr int ERR_INVALID_DURATION = -5;

int start(const std::string& configPath) {
    // Check if already running
    if (g_running.load()) {
        return ERR_ALREADY_RUNNING;
    }

    // Create and initialize the controller
    g_controller = std::make_unique<chroma_player::PlaybackController>();
    if (!g_controller->initialize(configPath)) {
        g_controller.reset();
        return ERR_INIT_FAILED;
    }

    // Start default playback
    g_controller->startDefaultPlayback();

    // Launch the run loop in a background thread
    g_running = true;
    g_playerThread = std::make_unique<std::thread>([]() {
        g_controller->runLoop();
        g_running = false;
    });

    return 0;
}

int play(const std::string& videoPath,
         const std::string& audioPath,
         double duration) {
    if (!g_running.load() || !g_controller) {
        return ERR_NOT_RUNNING;
    }

    if (videoPath.empty()) {
        return ERR_INVALID_VIDEO_PATH;
    }

    if (duration <= 0.0) {
        return ERR_INVALID_DURATION;
    }

    return g_controller->playCustom(videoPath, audioPath, duration);
}

int stop() {
    if (!g_running.load() && !g_controller) {
        return ERR_NOT_RUNNING;
    }

    // Shutdown the controller (signals runLoop to exit)
    if (g_controller) {
        g_controller->shutdown();
    }

    // Wait for the background thread to finish
    if (g_playerThread && g_playerThread->joinable()) {
        g_playerThread->join();
    }

    // Clean up
    g_playerThread.reset();
    g_controller.reset();
    g_running = false;

    return 0;
}

PYBIND11_MODULE(chroma_player, m) {
    m.doc() = "Chroma Key Desktop Video Player";

    m.def("start", &start,
          "Start the player in a background thread.\n\n"
          "Args:\n"
          "    config_path: Path to the JSON configuration file.\n\n"
          "Returns:\n"
          "    0 on success, negative error code on failure.\n"
          "    -1: Player is already running.\n"
          "    -2: Initialization failed.",
          py::arg("config_path") = "config.json");

    m.def("play", &play,
          "Send a play command to the running player.\n\n"
          "Args:\n"
          "    video_path: Path to the video file.\n"
          "    audio_path: Path to the audio file (empty string for no audio).\n"
          "    duration: Playback duration in seconds.\n\n"
          "Returns:\n"
          "    0 on success, negative error code on failure.\n"
          "    -3: Player is not running.\n"
          "    -4: Invalid video path (empty).\n"
          "    -5: Invalid duration (<=0).",
          py::arg("video_path"),
          py::arg("audio_path"),
          py::arg("duration"));

    m.def("stop", &stop,
          "Stop the player and release all resources.\n\n"
          "Returns:\n"
          "    0 on success, negative error code on failure.\n"
          "    -3: Player is not running.");

    // Expose error code constants for Python consumers
    m.attr("ERR_ALREADY_RUNNING") = ERR_ALREADY_RUNNING;
    m.attr("ERR_INIT_FAILED") = ERR_INIT_FAILED;
    m.attr("ERR_NOT_RUNNING") = ERR_NOT_RUNNING;
    m.attr("ERR_INVALID_VIDEO_PATH") = ERR_INVALID_VIDEO_PATH;
    m.attr("ERR_INVALID_DURATION") = ERR_INVALID_DURATION;
}
