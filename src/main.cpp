#include <iostream>
#include <string>
#include <csignal>
#include <atomic>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

#include "chroma_player/playback_controller.h"
#include <nlohmann/json.hpp>

namespace {

// Global controller pointer for signal handler access
std::atomic<chroma_player::PlaybackController*> g_controller{nullptr};

#ifdef _WIN32
BOOL WINAPI consoleHandler(DWORD signal) {
    if (signal == CTRL_C_EVENT || signal == CTRL_CLOSE_EVENT) {
        auto* ctrl = g_controller.load();
        if (ctrl) {
            ctrl->shutdown();
        }
        return TRUE;
    }
    return FALSE;
}
#else
void signalHandler(int signum) {
    (void)signum;
    auto* ctrl = g_controller.load();
    if (ctrl) {
        ctrl->shutdown();
    }
}
#endif

void printUsage(const char* programName) {
    std::cout << "Chroma Key Desktop Video Player\n"
              << "\n"
              << "Usage: " << programName << " [options]\n"
              << "\n"
              << "Options:\n"
              << "  --config <path>   Path to JSON configuration file (default: config.json)\n"
              << "  --help            Show this help message and exit\n"
              << "\n"
              << "The player renders video with chroma key transparency on a borderless\n"
              << "desktop window. Configure key color, tolerance, default video, and\n"
              << "window settings via the JSON config file.\n";
}

} // anonymous namespace

int main(int argc, char* argv[]) {
    std::string configPath = "config.json";

    // Parse command-line arguments
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "--help" || arg == "-h") {
            printUsage(argv[0]);
            return 0;
        } else if (arg == "--config" || arg == "-c") {
            if (i + 1 < argc) {
                configPath = argv[++i];
            } else {
                std::cerr << "Error: --config requires a file path argument\n";
                return 1;
            }
        } else {
            // Treat first positional argument as config path for backward compatibility
            configPath = arg;
        }
    }

    // Register signal handlers for graceful shutdown
#ifdef _WIN32
    SetConsoleCtrlHandler(consoleHandler, TRUE);
#else
    std::signal(SIGINT, signalHandler);
    std::signal(SIGTERM, signalHandler);
#endif

    // Initialize the playback controller
    chroma_player::PlaybackController controller;
    g_controller.store(&controller);

    if (!controller.initialize(configPath)) {
        std::cerr << "Error: Failed to initialize player with config: " << configPath << std::endl;
        g_controller.store(nullptr);
        return 1;
    }

    // Start default video playback (Requirement 3.1)
    // If default video is missing/unreadable, the controller logs an error
    // and displays a transparent window (Requirement 3.3)
    controller.startDefaultPlayback();

    // Start a stdin reader thread for receiving commands from Python
    std::thread stdinThread([&controller]() {
        std::string line;
        while (std::getline(std::cin, line)) {
            if (line.empty()) continue;
            try {
                auto j = nlohmann::json::parse(line);
                std::string command = j.value("command", "");
                if (command == "play") {
                    std::string videoPath = j.value("video_path", "");
                    std::string audioPath = j.value("audio_path", "");
                    double duration = j.value("duration", 0.0);
                    int result = controller.playCustom(videoPath, audioPath, duration);
                    std::cout << "{\"result\":" << result << "}" << std::endl;
                } else if (command == "stop") {
                    controller.shutdown();
                    break;
                }
            } catch (const std::exception& e) {
                std::cerr << "Invalid command: " << e.what() << std::endl;
            }
        }
    });
    stdinThread.detach();

    // Run the main playback loop (blocks until shutdown)
    controller.runLoop();

    // Clean up
    controller.shutdown();
    g_controller.store(nullptr);

    return 0;
}
