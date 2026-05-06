#pragma once

#include <string>
#include <cstdint>

struct AVFormatContext;
struct AVCodecContext;
struct SwrContext;

namespace chroma_player {

class AudioDecoder {
public:
    AudioDecoder();
    ~AudioDecoder();

    bool open(const std::string& filePath);
    void close();

    // Read PCM samples into buffer, returns bytes read
    int readSamples(uint8_t* buffer, int maxBytes);

    int getSampleRate() const;
    int getChannels() const;
    double getDuration() const;

    bool isOpen() const;

private:
    AVFormatContext* formatCtx_ = nullptr;
    AVCodecContext* codecCtx_ = nullptr;
    SwrContext* swrCtx_ = nullptr;
    int audioStreamIndex_ = -1;
    int sampleRate_ = 0;
    int channels_ = 0;
    double duration_ = 0.0;
};

} // namespace chroma_player
