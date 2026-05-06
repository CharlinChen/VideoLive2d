#include "chroma_player/audio_decoder.h"

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>
#include <libavutil/opt.h>
#include <libavutil/channel_layout.h>
}

namespace chroma_player {

// Output format constants: 16-bit signed PCM, stereo, 44100 Hz
static constexpr int OUTPUT_SAMPLE_RATE = 44100;
static constexpr int OUTPUT_CHANNELS = 2;
static constexpr AVSampleFormat OUTPUT_SAMPLE_FMT = AV_SAMPLE_FMT_S16;

AudioDecoder::AudioDecoder() = default;

AudioDecoder::~AudioDecoder() {
    close();
}

bool AudioDecoder::open(const std::string& filePath) {
    close();

    // Open input file
    if (avformat_open_input(&formatCtx_, filePath.c_str(), nullptr, nullptr) < 0) {
        return false;
    }

    // Retrieve stream information
    if (avformat_find_stream_info(formatCtx_, nullptr) < 0) {
        close();
        return false;
    }

    // Find the best audio stream
    audioStreamIndex_ = av_find_best_stream(formatCtx_, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (audioStreamIndex_ < 0) {
        close();
        return false;
    }

    AVStream* audioStream = formatCtx_->streams[audioStreamIndex_];
    AVCodecParameters* codecParams = audioStream->codecpar;

    // Find decoder
    const AVCodec* codec = avcodec_find_decoder(codecParams->codec_id);
    if (!codec) {
        close();
        return false;
    }

    // Allocate codec context
    codecCtx_ = avcodec_alloc_context3(codec);
    if (!codecCtx_) {
        close();
        return false;
    }

    // Copy codec parameters to context
    if (avcodec_parameters_to_context(codecCtx_, codecParams) < 0) {
        close();
        return false;
    }

    // Open codec
    if (avcodec_open2(codecCtx_, codec, nullptr) < 0) {
        close();
        return false;
    }

    // Calculate duration
    if (audioStream->duration != AV_NOPTS_VALUE) {
        duration_ = audioStream->duration * av_q2d(audioStream->time_base);
    } else if (formatCtx_->duration != AV_NOPTS_VALUE) {
        duration_ = formatCtx_->duration / static_cast<double>(AV_TIME_BASE);
    } else {
        duration_ = 0.0;
    }

    // Set up resampler to convert to 16-bit PCM stereo 44100Hz
    swrCtx_ = swr_alloc();
    if (!swrCtx_) {
        close();
        return false;
    }

    // Set input channel layout
    AVChannelLayout inChLayout;
    if (codecCtx_->ch_layout.nb_channels > 0) {
        av_channel_layout_copy(&inChLayout, &codecCtx_->ch_layout);
    } else {
        av_channel_layout_default(&inChLayout, 2);
    }

    // Set output channel layout (stereo)
    AVChannelLayout outChLayout;
    av_channel_layout_default(&outChLayout, OUTPUT_CHANNELS);

    // Configure resampler
    swr_alloc_set_opts2(&swrCtx_,
        &outChLayout, OUTPUT_SAMPLE_FMT, OUTPUT_SAMPLE_RATE,
        &inChLayout, codecCtx_->sample_fmt, codecCtx_->sample_rate,
        0, nullptr);

    av_channel_layout_uninit(&inChLayout);
    av_channel_layout_uninit(&outChLayout);

    if (!swrCtx_ || swr_init(swrCtx_) < 0) {
        close();
        return false;
    }

    // Store output parameters
    sampleRate_ = OUTPUT_SAMPLE_RATE;
    channels_ = OUTPUT_CHANNELS;

    return true;
}

void AudioDecoder::close() {
    if (swrCtx_) {
        swr_free(&swrCtx_);
    }
    if (codecCtx_) {
        avcodec_free_context(&codecCtx_);
    }
    if (formatCtx_) {
        avformat_close_input(&formatCtx_);
    }
    audioStreamIndex_ = -1;
    sampleRate_ = 0;
    channels_ = 0;
    duration_ = 0.0;
}

int AudioDecoder::readSamples(uint8_t* buffer, int maxBytes) {
    if (!formatCtx_ || !codecCtx_ || !swrCtx_ || !buffer || maxBytes <= 0) {
        return 0;
    }

    // Bytes per sample: 16-bit * channels
    const int bytesPerSample = 2 * channels_;
    int totalBytesRead = 0;

    AVFrame* frame = av_frame_alloc();
    AVPacket* packet = av_packet_alloc();
    if (!frame || !packet) {
        if (frame) av_frame_free(&frame);
        if (packet) av_packet_free(&packet);
        return 0;
    }

    while (totalBytesRead < maxBytes) {
        int ret = av_read_frame(formatCtx_, packet);
        if (ret < 0) {
            // End of file or error - flush decoder
            avcodec_send_packet(codecCtx_, nullptr);
            while (avcodec_receive_frame(codecCtx_, frame) == 0) {
                // Calculate max output samples for this frame
                int maxOutSamples = swr_get_out_samples(swrCtx_, frame->nb_samples);
                int remainingSamples = (maxBytes - totalBytesRead) / bytesPerSample;
                if (remainingSamples <= 0) break;

                int outSamples = (maxOutSamples < remainingSamples) ? maxOutSamples : remainingSamples;

                uint8_t* outBuf = buffer + totalBytesRead;
                int converted = swr_convert(swrCtx_,
                    &outBuf, outSamples,
                    (const uint8_t**)frame->data, frame->nb_samples);

                if (converted > 0) {
                    totalBytesRead += converted * bytesPerSample;
                }
            }
            break;
        }

        if (packet->stream_index != audioStreamIndex_) {
            av_packet_unref(packet);
            continue;
        }

        ret = avcodec_send_packet(codecCtx_, packet);
        av_packet_unref(packet);
        if (ret < 0) {
            continue;
        }

        while (avcodec_receive_frame(codecCtx_, frame) == 0) {
            // Calculate max output samples for this frame
            int maxOutSamples = swr_get_out_samples(swrCtx_, frame->nb_samples);
            int remainingSamples = (maxBytes - totalBytesRead) / bytesPerSample;
            if (remainingSamples <= 0) break;

            int outSamples = (maxOutSamples < remainingSamples) ? maxOutSamples : remainingSamples;

            uint8_t* outBuf = buffer + totalBytesRead;
            int converted = swr_convert(swrCtx_,
                &outBuf, outSamples,
                (const uint8_t**)frame->data, frame->nb_samples);

            if (converted > 0) {
                totalBytesRead += converted * bytesPerSample;
            }

            if (totalBytesRead >= maxBytes) break;
        }
    }

    av_frame_free(&frame);
    av_packet_free(&packet);
    return totalBytesRead;
}

int AudioDecoder::getSampleRate() const { return sampleRate_; }
int AudioDecoder::getChannels() const { return channels_; }
double AudioDecoder::getDuration() const { return duration_; }
bool AudioDecoder::isOpen() const { return formatCtx_ != nullptr; }

} // namespace chroma_player
