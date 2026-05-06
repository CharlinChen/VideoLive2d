#include "chroma_player/video_decoder.h"

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
}

namespace chroma_player {

VideoDecoder::VideoDecoder() = default;

VideoDecoder::~VideoDecoder() {
    close();
}

bool VideoDecoder::open(const std::string& filePath) {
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

    // Find the best video stream
    videoStreamIndex_ = av_find_best_stream(formatCtx_, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (videoStreamIndex_ < 0) {
        close();
        return false;
    }

    AVStream* videoStream = formatCtx_->streams[videoStreamIndex_];
    AVCodecParameters* codecParams = videoStream->codecpar;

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

    // Store video metadata
    width_ = codecCtx_->width;
    height_ = codecCtx_->height;

    // Calculate frame rate
    if (videoStream->avg_frame_rate.den != 0 && videoStream->avg_frame_rate.num != 0) {
        frameRate_ = av_q2d(videoStream->avg_frame_rate);
    } else if (videoStream->r_frame_rate.den != 0 && videoStream->r_frame_rate.num != 0) {
        frameRate_ = av_q2d(videoStream->r_frame_rate);
    } else {
        frameRate_ = 25.0; // fallback
    }

    // Calculate duration in seconds
    if (videoStream->duration != AV_NOPTS_VALUE) {
        duration_ = videoStream->duration * av_q2d(videoStream->time_base);
    } else if (formatCtx_->duration != AV_NOPTS_VALUE) {
        duration_ = formatCtx_->duration / static_cast<double>(AV_TIME_BASE);
    } else {
        duration_ = 0.0;
    }

    // Calculate total frames
    if (videoStream->nb_frames > 0) {
        totalFrames_ = videoStream->nb_frames;
    } else if (duration_ > 0 && frameRate_ > 0) {
        totalFrames_ = static_cast<int64_t>(duration_ * frameRate_ + 0.5);
    } else {
        totalFrames_ = 0;
    }

    // Initialize swscale context for conversion to BGRA
    swsCtx_ = sws_getContext(
        width_, height_, codecCtx_->pix_fmt,
        width_, height_, AV_PIX_FMT_BGRA,
        SWS_BILINEAR, nullptr, nullptr, nullptr);

    if (!swsCtx_) {
        close();
        return false;
    }

    return true;
}

void VideoDecoder::close() {
    if (swsCtx_) {
        sws_freeContext(swsCtx_);
        swsCtx_ = nullptr;
    }
    if (codecCtx_) {
        avcodec_free_context(&codecCtx_);
    }
    if (formatCtx_) {
        avformat_close_input(&formatCtx_);
    }
    videoStreamIndex_ = -1;
    duration_ = 0.0;
    frameRate_ = 0.0;
    width_ = 0;
    height_ = 0;
    totalFrames_ = 0;
}

bool VideoDecoder::getNextFrame(uint8_t* buffer, int width, int height) {
    if (!formatCtx_ || !codecCtx_ || !swsCtx_) {
        return false;
    }

    AVFrame* frame = av_frame_alloc();
    if (!frame) {
        return false;
    }

    AVPacket* packet = av_packet_alloc();
    if (!packet) {
        av_frame_free(&frame);
        return false;
    }

    bool gotFrame = false;

    while (!gotFrame) {
        int ret = av_read_frame(formatCtx_, packet);
        if (ret < 0) {
            // Try to flush the decoder
            avcodec_send_packet(codecCtx_, nullptr);
            ret = avcodec_receive_frame(codecCtx_, frame);
            if (ret == 0) {
                gotFrame = true;
            }
            av_packet_unref(packet);
            break;
        }

        if (packet->stream_index == videoStreamIndex_) {
            ret = avcodec_send_packet(codecCtx_, packet);
            if (ret < 0) {
                av_packet_unref(packet);
                continue;
            }

            ret = avcodec_receive_frame(codecCtx_, frame);
            if (ret == 0) {
                gotFrame = true;
            }
            // EAGAIN means we need more packets
        }

        av_packet_unref(packet);
    }

    if (gotFrame) {
        // Determine output dimensions (use requested or native)
        int outWidth = (width > 0) ? width : width_;
        int outHeight = (height > 0) ? height : height_;

        // If requested size differs from native, recreate swsCtx
        SwsContext* ctx = swsCtx_;
        bool tempCtx = false;
        if (outWidth != width_ || outHeight != height_) {
            ctx = sws_getContext(
                width_, height_, codecCtx_->pix_fmt,
                outWidth, outHeight, AV_PIX_FMT_BGRA,
                SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!ctx) {
                av_frame_free(&frame);
                av_packet_free(&packet);
                return false;
            }
            tempCtx = true;
        }

        // Convert to BGRA
        uint8_t* dstData[4] = { buffer, nullptr, nullptr, nullptr };
        int dstLinesize[4] = { outWidth * 4, 0, 0, 0 };

        sws_scale(ctx, frame->data, frame->linesize, 0, height_,
                  dstData, dstLinesize);

        if (tempCtx) {
            sws_freeContext(ctx);
        }
    }

    av_frame_free(&frame);
    av_packet_free(&packet);
    return gotFrame;
}

bool VideoDecoder::seekToFrame(int64_t frameIndex) {
    if (!formatCtx_ || !codecCtx_) {
        return false;
    }

    if (frameIndex < 0 || (totalFrames_ > 0 && frameIndex >= totalFrames_)) {
        return false;
    }

    AVStream* videoStream = formatCtx_->streams[videoStreamIndex_];

    // Convert frame index to timestamp in stream time base
    int64_t timestamp;
    if (frameRate_ > 0) {
        double timeSeconds = frameIndex / frameRate_;
        timestamp = static_cast<int64_t>(timeSeconds / av_q2d(videoStream->time_base));
    } else {
        timestamp = frameIndex;
    }

    // Seek to the nearest keyframe before the target
    int ret = av_seek_frame(formatCtx_, videoStreamIndex_, timestamp,
                            AVSEEK_FLAG_BACKWARD);
    if (ret < 0) {
        return false;
    }

    // Flush codec buffers after seek
    avcodec_flush_buffers(codecCtx_);

    // Decode frames until we reach the target frame
    AVFrame* frame = av_frame_alloc();
    AVPacket* packet = av_packet_alloc();
    if (!frame || !packet) {
        if (frame) av_frame_free(&frame);
        if (packet) av_packet_free(&packet);
        return false;
    }

    // Calculate target PTS
    int64_t targetPts = timestamp;
    bool reached = false;

    while (!reached) {
        int readRet = av_read_frame(formatCtx_, packet);
        if (readRet < 0) {
            break;
        }

        if (packet->stream_index == videoStreamIndex_) {
            ret = avcodec_send_packet(codecCtx_, packet);
            if (ret < 0) {
                av_packet_unref(packet);
                continue;
            }

            while (true) {
                ret = avcodec_receive_frame(codecCtx_, frame);
                if (ret < 0) {
                    break;
                }

                // Check if we've reached or passed the target timestamp
                if (frame->pts >= targetPts) {
                    reached = true;
                    break;
                }
            }
        }

        av_packet_unref(packet);
    }

    av_frame_free(&frame);
    av_packet_free(&packet);

    // Even if we didn't precisely reach the target, the seek positioned us
    // close enough for playback purposes. Return true if the seek itself succeeded.
    return true;
}

double VideoDecoder::getDuration() const { return duration_; }
double VideoDecoder::getFrameRate() const { return frameRate_; }
int VideoDecoder::getWidth() const { return width_; }
int VideoDecoder::getHeight() const { return height_; }
int64_t VideoDecoder::getTotalFrames() const { return totalFrames_; }
bool VideoDecoder::isOpen() const { return formatCtx_ != nullptr; }

} // namespace chroma_player
