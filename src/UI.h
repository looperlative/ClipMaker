// Copyright (c) 2026 Bob Amstadt
// SPDX-License-Identifier: MIT

#pragma once

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <string>
#include <vector>
#include <functional>
#include "Extractor.h"
#include "Config.h"

struct ExtractJob {
    std::string  inputPath;
    std::string  outputPath;
    double       inPoint    = 0.0;
    double       outPoint   = 0.0;
    EncodeMode   encodeMode = EncodeMode::StreamCopy;
    int          quality    = 18;
    bool         lowPower   = false;
    GpuDevice    gpu;
};

struct AppState {
    // Video info
    double duration    = 0.0;
    double currentTime = 0.0;
    bool   isPlaying   = false;
    bool   hasVideo    = false;
    int    videoW      = 0;
    int    videoH      = 0;
    double fps         = 0.0;

    // In/Out points (-1 = not set)
    double inPoint  = -1.0;
    double outPoint = -1.0;

    // Volume 0-1
    float volume = 1.0f;

    // Extraction state
    bool  extracting       = false;
    float extractProgress  = 0.0f;
    double extractCurrentSec = 0.0;
    std::string extractError;
    std::string lastOutputPath;

    // Encode mode, output format, quality
    EncodeMode   encodeMode    = EncodeMode::StreamCopy;
    OutputFormat outputFormat  = OutputFormat::MP4;
    int          encodeQuality = 18;    // QP 18 (best) .. 28 (fastest)
    bool         lowPower      = false; // VAAPI LOW_POWER entrypoint

    // Extraction queue
    std::vector<ExtractJob> extractQueue;
    bool queueRunning = false;
    int  queueIndex   = 0;   // which job is currently running

    // GPU device selection
    std::vector<GpuDevice> gpuDevices;    // all detected render nodes
    GpuDevice              selectedGpu;   // currently selected

    // Elapsed time for last completed job (seconds)
    double lastExtractElapsedSec = 0.0;

    // Status message
    std::string statusMsg;
    Uint32      statusExpiry = 0;  // SDL_GetTicks() expiry
};

// UI layout constants
struct Layout {
    // Computed from window size each frame
    SDL_Rect videoRect;
    SDL_Rect timelineRect;
    SDL_Rect controlsRect;
    SDL_Rect exportRect;
    int windowW = 0;
    int windowH = 0;

    static constexpr int kToolbarH   = 44;
    static constexpr int kTimelineH  = 56;
    static constexpr int kControlsH  = 44;
    static constexpr int kQueueRowH  = 20;
    static constexpr int kQueueHdrH  = 24;
    // Export bar height depends on encode mode — use exportHeightFor() below
    static constexpr int kExportHMax = 184;  // GPU mode (largest)

    // Export bar height for a given encode mode:
    //   StreamCopy  → 100px  (In/Out row + mode row + saved line)
    //   SW H.264/65 → 148px  (+ format/quality row)
    //   GPU H.264/65→ 184px  (+ GPU selector row)
    static int exportHeightFor(EncodeMode m) {
        if (m == EncodeMode::StreamCopy)  return 100;
        if (m == EncodeMode::VaapiH264 ||
            m == EncodeMode::VaapiHEVC)   return 184;
        return 148;
    }

    SDL_Rect queueRect = {};

    void compute(int w, int h, int queueJobs = 0,
                 EncodeMode encodeMode = EncodeMode::StreamCopy) {
        windowW = w;
        windowH = h;
        int exportH = exportHeightFor(encodeMode);
        int bottomH = kTimelineH + kControlsH + exportH;
        int queueH  = (queueJobs > 0) ? (kQueueHdrH + queueJobs * kQueueRowH + 6) : 0;
        int videoH  = h - kToolbarH - bottomH - queueH;
        videoRect    = { 0, kToolbarH, w, videoH };
        timelineRect = { 0, kToolbarH + videoH, w, kTimelineH };
        controlsRect = { 0, kToolbarH + videoH + kTimelineH, w, kControlsH };
        exportRect   = { 0, kToolbarH + videoH + kTimelineH + kControlsH, w, exportH };
        queueRect    = { 0, kToolbarH + videoH + kTimelineH + kControlsH + exportH, w, queueH };
    }
};

// Callbacks the UI fires back to main
struct UICallbacks {
    std::function<void()>             onOpenFile;
    std::function<void()>             onTogglePlayPause;
    std::function<void(double)>       onSeek;          // absolute seconds
    std::function<void(double)>       onSkip;          // relative seconds
    std::function<void()>             onSetIn;
    std::function<void()>             onSetOut;
    std::function<void()>             onClearIn;
    std::function<void()>             onClearOut;
    std::function<void()>             onGoToIn;
    std::function<void()>             onGoToOut;
    std::function<void(double)>       onNudgeIn;    // shift in point by delta seconds
    std::function<void(double)>       onNudgeOut;   // shift out point by delta seconds
    std::function<void(double)>       onSetInTime;  // set in point to exact seconds
    std::function<void(double)>       onSetOutTime; // set out point to exact seconds
    std::function<void(float)>        onVolumeChange;
    std::function<void()>             onExtract;
    std::function<void()>             onQueueAdd;     // add current clip to queue
    std::function<void(int)>          onQueueRemove;  // remove job at index
    std::function<void()>             onRunQueue;     // start running the queue
    std::function<void(EncodeMode)>        onEncodeModeChange;
    std::function<void(OutputFormat)>     onOutputFormatChange;
    std::function<void(int)>              onQualityChange;        // QP value 18-28
    std::function<void(bool)>             onLowPowerChange;
    std::function<void(GpuDevice)>        onGpuDeviceChange;
    std::function<void(int, GpuDevice)>  onQueueJobGpuChange;  // (jobIndex, newGpu)
};

class UI {
public:
    UI();
    ~UI();

    bool init(SDL_Renderer* renderer);
    void shutdown();

    // Handle a single SDL event; returns true if event was consumed by UI
    bool handleEvent(const SDL_Event& e, const AppState& state, const UICallbacks& cb, const Layout& layout);

    // Draw the entire UI (toolbar, timeline, controls, export bar)
    void draw(SDL_Renderer* renderer, const AppState& state, const Layout& layout);

    // Draw progress overlay when extracting
    void drawProgressOverlay(SDL_Renderer* renderer, const AppState& state, int winW, int winH);

    // Draw queue panel (visible when extractQueue non-empty)
    void drawQueuePanel(SDL_Renderer* renderer, const AppState& state, const Layout& layout);

private:
    TTF_Font* m_fontSm  = nullptr;  // 12px
    TTF_Font* m_fontMd  = nullptr;  // 14px
    TTF_Font* m_fontLg  = nullptr;  // 18px

    // Drag state for timeline
    bool   m_draggingTimeline = false;
    bool   m_draggingIn       = false;
    bool   m_draggingOut      = false;

    // Text-edit overlay for in/out point timestamps
    enum class EditTarget { None, In, Out };
    EditTarget  m_editTarget = EditTarget::None;
    std::string m_editBuf;
    SDL_Rect    m_editRect   = {};

    // Controls bar
    SDL_Rect m_btnPlay      = {};
    SDL_Rect m_btnSkipB     = {};
    SDL_Rect m_btnSkipF     = {};
    SDL_Rect m_sliderVolume = {};

    // Bottom bar — in/out row
    SDL_Rect m_btnSetIn      = {};
    SDL_Rect m_btnSetOut     = {};
    SDL_Rect m_btnClearIn    = {};
    SDL_Rect m_btnClearOut   = {};
    SDL_Rect m_btnGoIn       = {};
    SDL_Rect m_btnGoOut      = {};
    SDL_Rect m_btnNudgeInB1f  = {};
    SDL_Rect m_btnNudgeInF1f  = {};
    SDL_Rect m_btnNudgeInB1s  = {};
    SDL_Rect m_btnNudgeInF1s  = {};
    SDL_Rect m_btnNudgeOutB1f = {};
    SDL_Rect m_btnNudgeOutF1f = {};
    SDL_Rect m_btnNudgeOutB1s = {};
    SDL_Rect m_btnNudgeOutF1s = {};
    SDL_Rect m_btnExtract    = {};
    SDL_Rect m_btnQueueAdd   = {};
    SDL_Rect m_btnRunQueue   = {};
    std::vector<SDL_Rect> m_btnQueueRemove;  // one per queued job
    std::vector<SDL_Rect> m_btnQueueGpu;     // GPU cycle button per queued job

    // Bottom bar — encode options
    SDL_Rect m_btnReEncode   = {};
    SDL_Rect m_btnFormat     = {};
    SDL_Rect m_sliderQuality = {};
    SDL_Rect m_btnLowPower   = {};

    // GPU device selector buttons (one per detected render node, VAAPI only)
    std::vector<SDL_Rect> m_btnVaapiDevice;

    // Toolbar
    SDL_Rect m_btnOpen       = {};

    // Timeline bar (for seek + handle hit-testing)
    SDL_Rect m_timelineBar   = {};

    // Helpers
    void drawToolbar(SDL_Renderer* r, const AppState& s, const Layout& l);
    void drawTimeline(SDL_Renderer* r, const AppState& s, const Layout& l);
    void drawControls(SDL_Renderer* r, const AppState& s, const Layout& l);
    void drawExportBar(SDL_Renderer* r, const AppState& s, const Layout& l);
    void drawStatusToast(SDL_Renderer* r, const AppState& s, int winW, int winH);

    void drawText(SDL_Renderer* r, TTF_Font* font, const std::string& text,
                  int x, int y, SDL_Color color, bool centerX = false, bool centerY = false);
    SDL_Rect drawButton(SDL_Renderer* r, const std::string& label,
                        int x, int y, int w, int h,
                        SDL_Color bg, SDL_Color fg, SDL_Color border,
                        TTF_Font* font = nullptr);
    void fillRect(SDL_Renderer* r, SDL_Rect rect, SDL_Color c);
    void drawRect(SDL_Renderer* r, SDL_Rect rect, SDL_Color c, int thickness = 1);
    void drawRoundedRect(SDL_Renderer* r, SDL_Rect rect, SDL_Color fill, SDL_Color border, int radius);

    double timelineXToSeconds(int x, const SDL_Rect& bar, double duration);
    int    secondsToTimelineX(double t, const SDL_Rect& bar, double duration);

    std::string formatTime(double seconds);
};
