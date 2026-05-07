#include "chroma_player/config_manager.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <string>
#include <cstdlib>
#include <cstdio>

namespace chroma_player {

// Parse a hex color string like "#0000FF" or "0000FF" into RGB components.
// Returns true on success.
static bool parseHexColor(const std::string& hex, uint8_t& r, uint8_t& g, uint8_t& b) {
    std::string s = hex;
    if (!s.empty() && s[0] == '#') {
        s = s.substr(1);
    }
    if (s.size() != 6) {
        return false;
    }
    // Validate all characters are hex digits
    for (char c : s) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) {
            return false;
        }
    }
    unsigned long val = std::strtoul(s.c_str(), nullptr, 16);
    r = static_cast<uint8_t>((val >> 16) & 0xFF);
    g = static_cast<uint8_t>((val >> 8) & 0xFF);
    b = static_cast<uint8_t>(val & 0xFF);
    return true;
}

bool ConfigManager::load(const std::string& configPath) {
    // Start with defaults - if file is missing or malformed, defaults are used
    config_ = AppConfig{};

    std::ifstream file(configPath);
    if (!file.is_open()) {
        // File missing: use all defaults
        return false;
    }

    nlohmann::json j;
    try {
        j = nlohmann::json::parse(file);
    } catch (const nlohmann::json::parse_error&) {
        // Malformed JSON: use all defaults
        return false;
    }

    // Parse default_video
    if (j.contains("default_video") && j["default_video"].is_string()) {
        config_.defaultVideoPath = j["default_video"].get<std::string>();
    }

    // Parse chroma_key section
    if (j.contains("chroma_key") && j["chroma_key"].is_object()) {
        const auto& ck = j["chroma_key"];

        if (ck.contains("color") && ck["color"].is_string()) {
            uint8_t r, g, b;
            if (parseHexColor(ck["color"].get<std::string>(), r, g, b)) {
                config_.chromaKey.keyR = r;
                config_.chromaKey.keyG = g;
                config_.chromaKey.keyB = b;
            }
        }

        if (ck.contains("tolerance") && ck["tolerance"].is_number_integer()) {
            config_.chromaKey.tolerance = ck["tolerance"].get<int>();
        }
    }

    // Parse transition_mode
    if (j.contains("transition_mode") && j["transition_mode"].is_string()) {
        std::string mode = j["transition_mode"].get<std::string>();
        if (mode == "wait") {
            config_.transitionMode = TransitionMode::WaitForEnd;
        } else {
            config_.transitionMode = TransitionMode::Immediate;
        }
    }

    // Parse window section
    if (j.contains("window") && j["window"].is_object()) {
        const auto& win = j["window"];

        if (win.contains("width") && win["width"].is_number_integer()) {
            config_.windowWidth = win["width"].get<int>();
        }
        if (win.contains("height") && win["height"].is_number_integer()) {
            config_.windowHeight = win["height"].get<int>();
        }
        if (win.contains("x") && win["x"].is_number_integer()) {
            config_.windowX = win["x"].get<int>();
        }
        if (win.contains("y") && win["y"].is_number_integer()) {
            config_.windowY = win["y"].get<int>();
        }
    }

    // Parse buffer section
    if (j.contains("buffer") && j["buffer"].is_object()) {
        const auto& buf = j["buffer"];

        if (buf.contains("preload_frames") && buf["preload_frames"].is_number_integer()) {
            int val = buf["preload_frames"].get<int>();
            if (val <= 0) {
                fprintf(stderr, "[WARNING] buffer.preload_frames is %d (invalid), using default %d\n",
                        val, config_.buffer.preloadFrames);
            } else {
                config_.buffer.preloadFrames = val;
            }
        }

        if (buf.contains("queue_capacity") && buf["queue_capacity"].is_number_integer()) {
            int val = buf["queue_capacity"].get<int>();
            if (val <= 0) {
                fprintf(stderr, "[WARNING] buffer.queue_capacity is %d (invalid), using default %d\n",
                        val, config_.buffer.queueCapacity);
            } else {
                config_.buffer.queueCapacity = val;
            }
        }
    }

    return true;
}

const AppConfig& ConfigManager::getConfig() const {
    return config_;
}

} // namespace chroma_player
