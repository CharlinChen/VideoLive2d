#pragma once

#include <cstdint>

namespace chroma_player {

struct ChromaKeyConfig {
    uint8_t keyR = 0;
    uint8_t keyG = 0;
    uint8_t keyB = 255;  // Default #0000FF
    int tolerance = 30;   // Color tolerance (Euclidean distance in RGB space)
};

class ChromaKeyRenderer {
public:
    void setConfig(const ChromaKeyConfig& config);
    const ChromaKeyConfig& getConfig() const;

    // Process frame in-place: set alpha=0 for pixels within tolerance of key color
    void processFrame(uint8_t* bgraData, int width, int height);

private:
    ChromaKeyConfig config_;
};

} // namespace chroma_player
