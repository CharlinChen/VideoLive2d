#include "chroma_player/audio_player.h"

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#include <vector>
#include <cstring>

#pragma comment(lib, "winmm.lib")

namespace chroma_player {

// Number of wave buffers to cycle through for smooth playback
static constexpr int NUM_BUFFERS = 4;
static constexpr int BUFFER_DURATION_MS = 50; // 50ms per buffer

struct AudioPlayer::Impl {
    HWAVEOUT hWaveOut = nullptr;
    WAVEHDR waveHeaders[NUM_BUFFERS] = {};
    std::vector<uint8_t> bufferData[NUM_BUFFERS];

    int sampleRate = 0;
    int channels = 0;
    int bitsPerSample = 0;
    int blockAlign = 0;
    int bufferSize = 0;

    bool playing = false;
    bool initialized = false;

    std::vector<uint8_t> pendingData;
    CRITICAL_SECTION cs;
    bool csInitialized = false;

    void lock() { if (csInitialized) EnterCriticalSection(&cs); }
    void unlock() { if (csInitialized) LeaveCriticalSection(&cs); }
};

// WaveOut callback - uses DWORD_PTR to access Impl
static void CALLBACK waveOutCallback(
    HWAVEOUT hwo, UINT uMsg, DWORD_PTR dwInstance,
    DWORD_PTR dwParam1, DWORD_PTR /*dwParam2*/)
{
    if (uMsg != WOM_DONE) return;

    // We store a pointer to the Impl struct directly
    AudioPlayer::Impl* impl = reinterpret_cast<AudioPlayer::Impl*>(dwInstance);
    if (!impl || !impl->playing) return;

    WAVEHDR* hdr = reinterpret_cast<WAVEHDR*>(dwParam1);

    impl->lock();
    int bytesToCopy = static_cast<int>(
        (impl->pendingData.size() < static_cast<size_t>(impl->bufferSize))
            ? impl->pendingData.size()
            : static_cast<size_t>(impl->bufferSize));

    if (bytesToCopy > 0) {
        std::memcpy(hdr->lpData, impl->pendingData.data(), bytesToCopy);
        impl->pendingData.erase(
            impl->pendingData.begin(),
            impl->pendingData.begin() + bytesToCopy);
    }
    if (bytesToCopy < impl->bufferSize) {
        std::memset(hdr->lpData + bytesToCopy, 0,
                    impl->bufferSize - bytesToCopy);
    }
    impl->unlock();

    hdr->dwBufferLength = impl->bufferSize;
    waveOutWrite(hwo, hdr, sizeof(WAVEHDR));
}

AudioPlayer::AudioPlayer() : impl_(new Impl()) {}

AudioPlayer::~AudioPlayer() {
    shutdown();
    delete impl_;
}

bool AudioPlayer::initialize(int sampleRate, int channels, int bitsPerSample) {
    if (impl_->initialized) {
        shutdown();
    }

    InitializeCriticalSection(&impl_->cs);
    impl_->csInitialized = true;

    impl_->sampleRate = sampleRate;
    impl_->channels = channels;
    impl_->bitsPerSample = bitsPerSample;
    impl_->blockAlign = channels * (bitsPerSample / 8);
    impl_->bufferSize = (sampleRate * impl_->blockAlign * BUFFER_DURATION_MS) / 1000;

    // Set up wave format
    WAVEFORMATEX wfx = {};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = static_cast<WORD>(channels);
    wfx.nSamplesPerSec = static_cast<DWORD>(sampleRate);
    wfx.wBitsPerSample = static_cast<WORD>(bitsPerSample);
    wfx.nBlockAlign = static_cast<WORD>(impl_->blockAlign);
    wfx.nAvgBytesPerSec = static_cast<DWORD>(sampleRate * impl_->blockAlign);
    wfx.cbSize = 0;

    // Open wave output device
    MMRESULT result = waveOutOpen(
        &impl_->hWaveOut,
        WAVE_MAPPER,
        &wfx,
        reinterpret_cast<DWORD_PTR>(waveOutCallback),
        reinterpret_cast<DWORD_PTR>(impl_),
        CALLBACK_FUNCTION);

    if (result != MMSYSERR_NOERROR) {
        return false;
    }

    // Allocate and prepare buffers
    for (int i = 0; i < NUM_BUFFERS; ++i) {
        impl_->bufferData[i].resize(impl_->bufferSize, 0);
        impl_->waveHeaders[i] = {};
        impl_->waveHeaders[i].lpData = reinterpret_cast<LPSTR>(impl_->bufferData[i].data());
        impl_->waveHeaders[i].dwBufferLength = impl_->bufferSize;

        result = waveOutPrepareHeader(impl_->hWaveOut,
            &impl_->waveHeaders[i], sizeof(WAVEHDR));
        if (result != MMSYSERR_NOERROR) {
            shutdown();
            return false;
        }
    }

    impl_->initialized = true;
    return true;
}

void AudioPlayer::shutdown() {
    stop();

    if (impl_->hWaveOut) {
        waveOutReset(impl_->hWaveOut);

        for (int i = 0; i < NUM_BUFFERS; ++i) {
            if (impl_->waveHeaders[i].dwFlags & WHDR_PREPARED) {
                waveOutUnprepareHeader(impl_->hWaveOut,
                    &impl_->waveHeaders[i], sizeof(WAVEHDR));
            }
            impl_->waveHeaders[i] = {};
            impl_->bufferData[i].clear();
        }

        waveOutClose(impl_->hWaveOut);
        impl_->hWaveOut = nullptr;
    }

    if (impl_->csInitialized) {
        DeleteCriticalSection(&impl_->cs);
        impl_->csInitialized = false;
    }

    impl_->initialized = false;
    impl_->pendingData.clear();
}

void AudioPlayer::play() {
    if (!impl_->initialized || impl_->playing) return;

    impl_->playing = true;

    // Fill all buffers and submit them
    for (int i = 0; i < NUM_BUFFERS; ++i) {
        impl_->lock();
        int bytesToCopy = static_cast<int>(
            (impl_->pendingData.size() < static_cast<size_t>(impl_->bufferSize))
                ? impl_->pendingData.size()
                : static_cast<size_t>(impl_->bufferSize));

        if (bytesToCopy > 0) {
            std::memcpy(impl_->waveHeaders[i].lpData,
                        impl_->pendingData.data(), bytesToCopy);
            impl_->pendingData.erase(
                impl_->pendingData.begin(),
                impl_->pendingData.begin() + bytesToCopy);
        }
        if (bytesToCopy < impl_->bufferSize) {
            std::memset(impl_->waveHeaders[i].lpData + bytesToCopy, 0,
                        impl_->bufferSize - bytesToCopy);
        }
        impl_->unlock();

        impl_->waveHeaders[i].dwBufferLength = impl_->bufferSize;
        waveOutWrite(impl_->hWaveOut, &impl_->waveHeaders[i], sizeof(WAVEHDR));
    }
}

void AudioPlayer::stop() {
    if (!impl_->initialized) return;

    impl_->playing = false;

    if (impl_->hWaveOut) {
        waveOutReset(impl_->hWaveOut);
    }

    impl_->lock();
    impl_->pendingData.clear();
    impl_->unlock();
}

void AudioPlayer::submitBuffer(const uint8_t* data, int size) {
    if (!impl_->initialized || !data || size <= 0) return;

    impl_->lock();
    impl_->pendingData.insert(impl_->pendingData.end(), data, data + size);
    impl_->unlock();
}

bool AudioPlayer::isPlaying() const {
    return impl_ ? impl_->playing : false;
}

} // namespace chroma_player

#else
// Non-Windows stub
namespace chroma_player {

struct AudioPlayer::Impl {
    bool playing = false;
};

AudioPlayer::AudioPlayer() : impl_(new Impl()) {}
AudioPlayer::~AudioPlayer() { shutdown(); delete impl_; }

bool AudioPlayer::initialize(int, int, int) { return false; }
void AudioPlayer::shutdown() { if (impl_) impl_->playing = false; }
void AudioPlayer::play() {}
void AudioPlayer::stop() { if (impl_) impl_->playing = false; }
void AudioPlayer::submitBuffer(const uint8_t*, int) {}
bool AudioPlayer::isPlaying() const { return impl_ ? impl_->playing : false; }

} // namespace chroma_player

#endif
