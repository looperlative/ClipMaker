// Copyright (c) 2026 Bob Amstadt
// SPDX-License-Identifier: MIT

#include "VideoPlayer.h"
#include <cstring>
#include <cmath>
#include <algorithm>

extern "C" {
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
}

static double tsToSeconds(int64_t ts, AVRational tb) {
    if (ts == AV_NOPTS_VALUE) return 0.0;
    return av_q2d(tb) * (double)ts;
}

VideoPlayer::VideoPlayer() {}

VideoPlayer::~VideoPlayer() {
    close();
}

bool VideoPlayer::open(const std::string& path) {
    close();

    m_filePath = path;
    m_quit     = false;

    // Open format context
    if (avformat_open_input(&m_fmtCtx, path.c_str(), nullptr, nullptr) < 0)
        return false;
    if (avformat_find_stream_info(m_fmtCtx, nullptr) < 0)
        return false;

    m_duration = (m_fmtCtx->duration != AV_NOPTS_VALUE)
        ? (double)m_fmtCtx->duration / AV_TIME_BASE
        : 0.0;

    // Find best video/audio streams
    m_vStreamIdx = av_find_best_stream(m_fmtCtx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    m_aStreamIdx = av_find_best_stream(m_fmtCtx, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);

    // Open video codec
    if (m_vStreamIdx >= 0) {
        AVStream* vs = m_fmtCtx->streams[m_vStreamIdx];
        const AVCodec* vCodec = avcodec_find_decoder(vs->codecpar->codec_id);
        if (!vCodec) return false;
        m_vCodecCtx = avcodec_alloc_context3(vCodec);
        avcodec_parameters_to_context(m_vCodecCtx, vs->codecpar);
        m_vCodecCtx->thread_count = 4;
        if (avcodec_open2(m_vCodecCtx, vCodec, nullptr) < 0) return false;

        m_videoWidth  = m_vCodecCtx->width;
        m_videoHeight = m_vCodecCtx->height;

        // Read rotation metadata (phone/tablet videos are often stored rotated)
        m_rotation = 0;
        {
            const AVPacketSideData* sd = av_packet_side_data_get(
                vs->codecpar->coded_side_data,
                vs->codecpar->nb_coded_side_data,
                AV_PKT_DATA_DISPLAYMATRIX);
            if (sd) {
                double angle = av_display_rotation_get(
                    reinterpret_cast<const int32_t*>(sd->data));
                if (!std::isnan(angle)) {
                    // av_display_rotation_get returns clockwise degrees;
                    // snap to nearest 90° and keep in [0, 360)
                    int deg = -(int)std::round(angle);
                    deg = ((deg % 360) + 360) % 360;
                    m_rotation = (deg + 45) / 90 * 90 % 360;
                }
            }
        }

        AVRational fr = vs->avg_frame_rate;
        m_fps = (fr.den > 0) ? av_q2d(fr) : 25.0;

        // SwsContext: decode to YUV420P for SDL texture
        m_swsCtx = sws_getContext(
            m_videoWidth, m_videoHeight, m_vCodecCtx->pix_fmt,
            m_videoWidth, m_videoHeight, AV_PIX_FMT_YUV420P,
            SWS_BILINEAR, nullptr, nullptr, nullptr);
    }

    // Open audio codec
    if (m_aStreamIdx >= 0) {
        AVStream* as = m_fmtCtx->streams[m_aStreamIdx];
        const AVCodec* aCodec = avcodec_find_decoder(as->codecpar->codec_id);
        if (aCodec) {
            m_aCodecCtx = avcodec_alloc_context3(aCodec);
            avcodec_parameters_to_context(m_aCodecCtx, as->codecpar);
            if (avcodec_open2(m_aCodecCtx, aCodec, nullptr) < 0) {
                avcodec_free_context(&m_aCodecCtx);
                m_aStreamIdx = -1;
            }
        }
    }

    // Set up SDL audio
    if (m_aCodecCtx) {
        SDL_AudioSpec want{}, got{};
        want.freq     = 44100;
        want.format   = AUDIO_S16SYS;
        want.channels = 2;
        want.samples  = 1024;
        want.callback = audioCallback;
        want.userdata = this;

        m_audioDevice = SDL_OpenAudioDevice(nullptr, 0, &want, &got, 0);

        m_swrCtx = swr_alloc();
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        AVChannelLayout srcLayout = m_aCodecCtx->ch_layout;
        swr_alloc_set_opts2(&m_swrCtx,
            &stereo,          AV_SAMPLE_FMT_S16, 44100,
            &srcLayout, m_aCodecCtx->sample_fmt, m_aCodecCtx->sample_rate,
            0, nullptr);
        swr_init(m_swrCtx);
    }

    m_isOpen    = true;
    m_currentPts = 0.0;

    // Start decode thread
    m_decodeThread = std::thread(&VideoPlayer::decodeThread, this);
    if (m_aCodecCtx && m_audioDevice)
        m_audioThread = std::thread(&VideoPlayer::audioThread, this);

    return true;
}

void VideoPlayer::close() {
    m_quit    = true;
    m_playing = false;

    m_frameCv.notify_all();
    m_audioCv.notify_all();

    if (m_decodeThread.joinable()) m_decodeThread.join();
    if (m_audioThread.joinable())  m_audioThread.join();

    if (m_audioDevice) {
        SDL_CloseAudioDevice(m_audioDevice);
        m_audioDevice = 0;
    }

    if (m_texture) { SDL_DestroyTexture(m_texture); m_texture = nullptr; }

    if (m_swsCtx)    { sws_freeContext(m_swsCtx);    m_swsCtx    = nullptr; }
    if (m_swrCtx)    { swr_free(&m_swrCtx);           m_swrCtx    = nullptr; }
    if (m_vCodecCtx) { avcodec_free_context(&m_vCodecCtx); }
    if (m_aCodecCtx) { avcodec_free_context(&m_aCodecCtx); }
    if (m_fmtCtx)    { avformat_close_input(&m_fmtCtx); }

    while (!m_frameQueue.empty()) m_frameQueue.pop();
    while (!m_audioQueue.empty()) m_audioQueue.pop();
    m_audioBuf.clear();
    m_audioBufPos = 0;

    m_isOpen     = false;
    m_vStreamIdx = -1;
    m_aStreamIdx = -1;
    m_duration   = 0.0;
    m_currentPts = 0.0;
    m_rotation   = 0;
}

void VideoPlayer::play() {
    if (!m_isOpen) return;
    if (m_playing) return;
    m_playing   = true;
    m_startTime = (double)SDL_GetTicks64() / 1000.0 - m_currentPts.load();
    if (m_audioDevice) SDL_PauseAudioDevice(m_audioDevice, 0);
    m_frameCv.notify_all();
    m_audioCv.notify_all();
}

void VideoPlayer::pause() {
    if (!m_playing) return;
    m_playing  = false;
    m_pausedAt = m_currentPts.load();
    if (m_audioDevice) SDL_PauseAudioDevice(m_audioDevice, 1);
}

void VideoPlayer::togglePlayPause() {
    if (m_playing) pause();
    else           play();
}

void VideoPlayer::seek(double seconds) {
    if (!m_isOpen) return;
    seconds = std::max(0.0, std::min(seconds, m_duration));
    m_seekTarget    = seconds;
    m_seekRequested = true;
    m_frameCv.notify_all();
    m_audioCv.notify_all();
}

void VideoPlayer::setVolume(float v) {
    std::lock_guard<std::mutex> lk(m_volumeMutex);
    m_volume = std::max(0.0f, std::min(1.0f, v));
}

// ─── Decode Thread ────────────────────────────────────────────────────────────

void VideoPlayer::decodeThread() {
    AVPacket* pkt   = av_packet_alloc();
    AVFrame*  frame = av_frame_alloc();

    auto flushVideoCodec = [&]() {
        avcodec_flush_buffers(m_vCodecCtx);
        if (m_aCodecCtx) avcodec_flush_buffers(m_aCodecCtx);
        std::lock_guard<std::mutex> lk(m_frameMutex);
        while (!m_frameQueue.empty()) m_frameQueue.pop();
    };

    while (!m_quit) {
        // Handle seek
        if (m_seekRequested.exchange(false)) {
            double target = m_seekTarget.load();
            int64_t ts = (int64_t)(target * AV_TIME_BASE);
            av_seek_frame(m_fmtCtx, -1, ts, AVSEEK_FLAG_BACKWARD);
            flushVideoCodec();
            {
                std::lock_guard<std::mutex> lk(m_audioMutex);
                while (!m_audioQueue.empty()) m_audioQueue.pop();
            }
            {
                std::lock_guard<std::mutex> lk(m_audioBufMutex);
                m_audioBuf.clear();
                m_audioBufPos = 0;
            }
            m_currentPts = target;
            m_startTime  = (double)SDL_GetTicks64() / 1000.0 - target;
        }

        // Wait if paused and queue is full
        {
            std::unique_lock<std::mutex> lk(m_frameMutex);
            m_frameCv.wait(lk, [&]{
                return m_quit || m_seekRequested ||
                       (int)m_frameQueue.size() < kMaxFrames;
            });
        }
        if (m_quit) break;
        if (m_seekRequested) continue;

        int ret = av_read_frame(m_fmtCtx, pkt);
        if (ret == AVERROR_EOF) {
            // End of file — wait until seek or quit
            std::unique_lock<std::mutex> lk(m_frameMutex);
            m_frameCv.wait_for(lk, std::chrono::milliseconds(100), [&]{
                return m_quit || m_seekRequested;
            });
            continue;
        }
        if (ret < 0) continue;

        if (pkt->stream_index == m_vStreamIdx && m_vCodecCtx) {
            avcodec_send_packet(m_vCodecCtx, pkt);
            while (avcodec_receive_frame(m_vCodecCtx, frame) == 0) {
                AVStream* vs = m_fmtCtx->streams[m_vStreamIdx];
                double pts = tsToSeconds(frame->best_effort_timestamp, vs->time_base);

                // Convert to YUV420P
                AVFrame* dst = av_frame_alloc();
                dst->format = AV_PIX_FMT_YUV420P;
                dst->width  = m_videoWidth;
                dst->height = m_videoHeight;
                av_image_alloc(dst->data, dst->linesize,
                               m_videoWidth, m_videoHeight, AV_PIX_FMT_YUV420P, 32);
                sws_scale(m_swsCtx,
                          frame->data, frame->linesize, 0, m_videoHeight,
                          dst->data, dst->linesize);

                RawFrame rf;
                rf.pts     = pts;
                rf.yStride = dst->linesize[0];
                rf.uStride = dst->linesize[1];
                rf.vStride = dst->linesize[2];
                int ySize  = dst->linesize[0] * m_videoHeight;
                int uSize  = dst->linesize[1] * (m_videoHeight / 2);
                int vSize  = dst->linesize[2] * (m_videoHeight / 2);
                rf.yPlane.assign(dst->data[0], dst->data[0] + ySize);
                rf.uPlane.assign(dst->data[1], dst->data[1] + uSize);
                rf.vPlane.assign(dst->data[2], dst->data[2] + vSize);

                av_freep(&dst->data[0]);
                av_frame_free(&dst);

                {
                    std::lock_guard<std::mutex> lk(m_frameMutex);
                    m_frameQueue.push(std::move(rf));
                }
                m_frameCv.notify_one();
            }
        } else if (pkt->stream_index == m_aStreamIdx && m_aCodecCtx) {
            avcodec_send_packet(m_aCodecCtx, pkt);
            while (avcodec_receive_frame(m_aCodecCtx, frame) == 0) {
                AVStream* as = m_fmtCtx->streams[m_aStreamIdx];
                double pts = tsToSeconds(frame->best_effort_timestamp, as->time_base);

                // Resample to S16 stereo 44100
                int outSamples = av_rescale_rnd(
                    swr_get_delay(m_swrCtx, m_aCodecCtx->sample_rate) + frame->nb_samples,
                    44100, m_aCodecCtx->sample_rate, AV_ROUND_UP);

                std::vector<uint8_t> buf(outSamples * 2 * sizeof(int16_t));
                uint8_t* outPtr = buf.data();
                int converted = swr_convert(m_swrCtx,
                    &outPtr, outSamples,
                    (const uint8_t**)frame->data, frame->nb_samples);
                if (converted > 0) {
                    buf.resize(converted * 2 * sizeof(int16_t));
                    AudioChunk chunk;
                    chunk.data = std::move(buf);
                    chunk.pts  = pts;
                    std::unique_lock<std::mutex> lk(m_audioMutex);
                    m_audioCv.wait(lk, [&]{
                        return m_quit || (int)m_audioQueue.size() < kMaxAudioChunks;
                    });
                    m_audioQueue.push(std::move(chunk));
                    m_audioCv.notify_one();
                }
            }
        }

        av_packet_unref(pkt);
    }

    av_packet_free(&pkt);
    av_frame_free(&frame);
}

// ─── Audio Thread (feeds m_audioBuf from m_audioQueue) ───────────────────────

void VideoPlayer::audioThread() {
    while (!m_quit) {
        AudioChunk chunk;
        {
            std::unique_lock<std::mutex> lk(m_audioMutex);
            m_audioCv.wait(lk, [&]{
                return m_quit || !m_audioQueue.empty();
            });
            if (m_quit) break;
            if (m_audioQueue.empty()) continue;
            chunk = std::move(m_audioQueue.front());
            m_audioQueue.pop();
            m_audioCv.notify_one();
        }

        // Wait until there's room in the audio buffer
        while (!m_quit) {
            {
                std::lock_guard<std::mutex> lk(m_audioBufMutex);
                size_t remaining = m_audioBuf.size() - m_audioBufPos;
                if (remaining < 64 * 1024) {
                    // Append
                    if (m_audioBufPos > 0) {
                        m_audioBuf.erase(m_audioBuf.begin(),
                                         m_audioBuf.begin() + m_audioBufPos);
                        m_audioBufPos = 0;
                    }
                    m_audioBuf.insert(m_audioBuf.end(),
                                      chunk.data.begin(), chunk.data.end());
                    break;
                }
            }
            SDL_Delay(5);
        }
    }
}

// ─── SDL Audio Callback ───────────────────────────────────────────────────────

void VideoPlayer::audioCallback(void* userdata, Uint8* stream, int len) {
    VideoPlayer* self = static_cast<VideoPlayer*>(userdata);
    SDL_memset(stream, 0, len);

    if (!self->m_playing) return;

    std::lock_guard<std::mutex> lk(self->m_audioBufMutex);
    size_t available = self->m_audioBuf.size() - self->m_audioBufPos;
    size_t toCopy    = std::min((size_t)len, available);
    if (toCopy == 0) return;

    float vol;
    { std::lock_guard<std::mutex> vl(self->m_volumeMutex); vol = self->m_volume; }

    SDL_MixAudioFormat(stream,
        self->m_audioBuf.data() + self->m_audioBufPos,
        AUDIO_S16SYS, (Uint32)toCopy,
        (int)(vol * SDL_MIX_MAXVOLUME));

    self->m_audioBufPos += toCopy;
}

// ─── Update / Render ─────────────────────────────────────────────────────────

bool VideoPlayer::update(SDL_Renderer* renderer, SDL_Rect destRect) {
    if (!m_isOpen) return false;

    // Advance clock
    if (m_playing) {
        double wallNow = (double)SDL_GetTicks64() / 1000.0;
        double clockPts = wallNow - m_startTime;
        m_currentPts = std::min(clockPts, m_duration);
    }

    double now = m_currentPts.load();

    // Find the best frame to display
    bool gotFrame = false;
    {
        std::lock_guard<std::mutex> lk(m_frameMutex);
        while (m_frameQueue.size() > 1 && m_frameQueue.front().pts < now - 0.05) {
            m_frameQueue.pop();
        }
        if (!m_frameQueue.empty()) {
            const RawFrame& rf = m_frameQueue.front();
            if (rf.pts <= now + 0.05) {
                // Upload to texture
                if (!m_texture) {
                    m_texture = SDL_CreateTexture(renderer,
                        SDL_PIXELFORMAT_IYUV,
                        SDL_TEXTUREACCESS_STREAMING,
                        m_videoWidth, m_videoHeight);
                }
                SDL_UpdateYUVTexture(m_texture, nullptr,
                    rf.yPlane.data(), rf.yStride,
                    rf.uPlane.data(), rf.uStride,
                    rf.vPlane.data(), rf.vStride);
                m_texturePts = rf.pts;
                m_frameQueue.pop();
                gotFrame = true;
                m_frameCv.notify_one();
            }
        }
    }

    if (m_texture) {
        // Letterbox using display dimensions (swapped for 90°/270° rotated video)
        bool swapped = (m_rotation == 90 || m_rotation == 270);
        int dispW = swapped ? m_videoHeight : m_videoWidth;
        int dispH = swapped ? m_videoWidth  : m_videoHeight;
        float scale = std::min((float)destRect.w / dispW, (float)destRect.h / dispH);

        // Center point of where the video will appear on screen
        int cx = destRect.x + (destRect.w - (int)(dispW * scale)) / 2 + (int)(dispW * scale) / 2;
        int cy = destRect.y + (destRect.h - (int)(dispH * scale)) / 2 + (int)(dispH * scale) / 2;

        // dst rect uses raw (pre-rotation) dimensions; SDL rotates it into place
        int dw = (int)(m_videoWidth  * scale);
        int dh = (int)(m_videoHeight * scale);
        SDL_Rect dst = { cx - dw / 2, cy - dh / 2, dw, dh };

        SDL_RenderCopyEx(renderer, m_texture, nullptr, &dst,
                         (double)m_rotation, nullptr, SDL_FLIP_NONE);
    }

    return gotFrame;
}
