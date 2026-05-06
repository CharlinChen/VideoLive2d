#pragma once

#include <string>
#include <cstdint>

struct AVFormatContext;
struct AVCodecContext;
struct SwsContext;

namespace chroma_player {

class VideoDecoder {
public:
    VideoDecoder();
    ~VideoDecoder();

    bool open(const std::string& filePath);
    void close();

    // Get next frame as BGRA data
    bool getNextFrame(uint8_t* buffer, int width, int height);

    // Seek to specific frame (for reverse playback)
    bool seekToFrame(int64_t frameIndex);

    // Video metadata
    double getDuration() const;
    double getFrameRate() const;
    int getWidth() const;
    int getHeight() const;
    int64_t getTotalFrames() const;

    bool isOpen() const;

private:
    AVFormatContext* formatCtx_ = nullptr;
    AVCodecContext* codecCtx_ = nullptr;
    SwsContext* swsCtx_ = nullptr;
    int videoStreamIndex_ = -1;
    double duration_ = 0.0;
    double frameRate_ = 0.0;
    int width_ = 0;
    int height_ = 0;
    int64_t totalFrames_ = 0;
};

} // namespace chroma_player
