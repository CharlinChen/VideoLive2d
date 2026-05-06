#pragma once

#include <cstdint>

namespace chroma_player {

class AudioPlayer {
public:
    struct Impl;  // Public for callback access

    AudioPlayer();
    ~AudioPlayer();

    bool initialize(int sampleRate, int channels, int bitsPerSample);
    void shutdown();

    void play();
    void stop();
    void submitBuffer(const uint8_t* data, int size);

    bool isPlaying() const;

private:
    Impl* impl_ = nullptr;
};

} // namespace chroma_player
