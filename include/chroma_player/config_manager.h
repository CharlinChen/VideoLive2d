#pragma once

#include <string>
#include "chroma_player/chroma_key_renderer.h"

namespace chroma_player {

enum class TransitionMode {
    Immediate,
    WaitForEnd
};

struct BufferConfig {
    int preloadFrames = 5;    // Number of frames to preload before transition
    int queueCapacity = 10;   // Frame queue capacity
};

struct AppConfig {
    std::string defaultVideoPath;
    ChromaKeyConfig chromaKey;
    TransitionMode transitionMode = TransitionMode::Immediate;
    int windowWidth = 640;
    int windowHeight = 480;
    int windowX = 100;
    int windowY = 100;
    BufferConfig buffer;
};

class ConfigManager {
public:
    bool load(const std::string& configPath);
    const AppConfig& getConfig() const;

private:
    AppConfig config_;
};

} // namespace chroma_player
