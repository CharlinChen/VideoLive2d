#include "chroma_player/chroma_key_renderer.h"
#include <cmath>

namespace chroma_player {

void ChromaKeyRenderer::setConfig(const ChromaKeyConfig& config) {
    config_ = config;
}

const ChromaKeyConfig& ChromaKeyRenderer::getConfig() const {
    return config_;
}

void ChromaKeyRenderer::processFrame(uint8_t* bgraData, int width, int height) {
    if (!bgraData || width <= 0 || height <= 0) {
        return;
    }

    const double tolerance = static_cast<double>(config_.tolerance);
    // Soft edge: pixels within tolerance are fully transparent,
    // pixels between tolerance and tolerance+softness get gradual alpha
    const double softness = tolerance * 0.4;  // 40% of tolerance as soft edge
    const double innerLimit = tolerance;
    const double outerLimit = tolerance + softness;
    const int totalPixels = width * height;

    for (int i = 0; i < totalPixels; ++i) {
        const int offset = i * 4;
        // BGRA layout: [B, G, R, A]
        const double db = static_cast<double>(bgraData[offset + 0]) - static_cast<double>(config_.keyB);
        const double dg = static_cast<double>(bgraData[offset + 1]) - static_cast<double>(config_.keyG);
        const double dr = static_cast<double>(bgraData[offset + 2]) - static_cast<double>(config_.keyR);

        const double dist = std::sqrt(dr * dr + dg * dg + db * db);

        if (dist <= innerLimit) {
            // Fully transparent - premultiplied alpha requires RGB=0
            bgraData[offset + 0] = 0;
            bgraData[offset + 1] = 0;
            bgraData[offset + 2] = 0;
            bgraData[offset + 3] = 0;
        } else if (dist < outerLimit) {
            // Soft edge: gradual transparency
            double alpha = (dist - innerLimit) / softness;  // 0.0 to 1.0
            uint8_t a = static_cast<uint8_t>(alpha * 255.0);
            // Premultiplied alpha: multiply RGB by alpha fraction
            bgraData[offset + 0] = static_cast<uint8_t>(bgraData[offset + 0] * alpha);
            bgraData[offset + 1] = static_cast<uint8_t>(bgraData[offset + 1] * alpha);
            bgraData[offset + 2] = static_cast<uint8_t>(bgraData[offset + 2] * alpha);
            bgraData[offset + 3] = a;
        }
        // Otherwise, leave pixel unchanged (fully opaque)
    }
}

} // namespace chroma_player
