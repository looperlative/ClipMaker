// Copyright (c) 2026 Bob Amstadt
// SPDX-License-Identifier: MIT

#pragma once

#include <SDL2/SDL.h>
#include <string>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <functional>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/time.h>
#include <libavutil/display.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
}

struct VideoFrame {
    SDL_Texture* texture = nullptr;
    double pts = 0.0;
};

class VideoPlayer {
public:
    VideoPlayer();
    ~VideoPlayer();

    bool open(const std::string& path);
    void close();

    void play();
    void pause();
    void togglePlayPause();
    void seek(double seconds);

    bool isOpen()    const { return m_isOpen; }
    bool isPlaying() const { return m_playing; }

    double currentTime() const { return m_currentPts; }
    double duration()    const { return m_duration; }

    int videoWidth()   const { return m_videoWidth; }
    int videoHeight()  const { return m_videoHeight; }
    int displayWidth() const { return (m_rotation==90||m_rotation==270) ? m_videoHeight : m_videoWidth; }
    int displayHeight()const { return (m_rotation==90||m_rotation==270) ? m_videoWidth  : m_videoHeight; }
    int rotation()     const { return m_rotation; }
    double fps()       const { return m_fps; }

    // Call from main thread each frame; renders to renderer if a new frame is ready.
    // Returns true if a new frame was drawn.
    bool update(SDL_Renderer* renderer, SDL_Rect destRect);

    void setVolume(float v);   // 0.0 - 1.0

    const std::string& filePath() const { return m_filePath; }

private:
    void decodeThread();
    void audioThread();
    void flushQueues();

    std::string         m_filePath;
    bool                m_isOpen    = false;
    std::atomic<bool>   m_playing   = false;
    std::atomic<bool>   m_quit      = false;
    std::atomic<bool>   m_seekRequested = false;
    std::atomic<double> m_seekTarget    = 0.0;

    // FFmpeg
    AVFormatContext*    m_fmtCtx    = nullptr;
    AVCodecContext*     m_vCodecCtx = nullptr;
    AVCodecContext*     m_aCodecCtx = nullptr;
    int                 m_vStreamIdx = -1;
    int                 m_aStreamIdx = -1;
    SwsContext*         m_swsCtx    = nullptr;
    SwrContext*         m_swrCtx    = nullptr;

    double              m_duration  = 0.0;
    double              m_fps       = 0.0;
    int                 m_videoWidth  = 0;
    int                 m_videoHeight = 0;
    int                 m_rotation    = 0;   // 0, 90, 180, 270 — degrees clockwise

    // Timing
    std::atomic<double> m_currentPts = 0.0;
    double              m_startTime  = 0.0;   // SDL_GetTicks64 at play start
    double              m_pausedAt   = 0.0;

    // Video frame queue (decoded, ready to display)
    struct RawFrame {
        std::vector<uint8_t> yPlane, uPlane, vPlane;
        int yStride = 0, uStride = 0, vStride = 0;
        double pts = 0.0;
    };
    std::queue<RawFrame>        m_frameQueue;
    std::mutex                  m_frameMutex;
    std::condition_variable     m_frameCv;
    static constexpr int        kMaxFrames = 8;

    // Audio queue
    struct AudioChunk {
        std::vector<uint8_t> data;
        double pts = 0.0;
    };
    std::queue<AudioChunk>      m_audioQueue;
    std::mutex                  m_audioMutex;
    std::condition_variable     m_audioCv;
    static constexpr int        kMaxAudioChunks = 32;

    SDL_AudioDeviceID           m_audioDevice = 0;
    float                       m_volume = 1.0f;
    std::mutex                  m_volumeMutex;

    // Audio callback buffer
    std::vector<uint8_t>        m_audioBuf;
    size_t                      m_audioBufPos = 0;
    std::mutex                  m_audioBufMutex;

    // Threads
    std::thread                 m_decodeThread;
    std::thread                 m_audioThread;

    // Current SDL texture
    SDL_Texture*                m_texture = nullptr;
    double                      m_texturePts = -1.0;

    static void audioCallback(void* userdata, Uint8* stream, int len);
};
