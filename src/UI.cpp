// Copyright (c) 2026 Bob Amstadt
// SPDX-License-Identifier: MIT

#include "UI.h"
#include <SDL2/SDL2_gfxPrimitives.h>
#include <cmath>
#include <cstring>
#include <sstream>
#include <iomanip>

// ─── Colour palette ───────────────────────────────────────────────────────────
static constexpr SDL_Color kBgPrimary    = { 26,  26,  26, 255 };
static constexpr SDL_Color kBgSecondary  = { 36,  36,  36, 255 };
static constexpr SDL_Color kBgTertiary   = { 46,  46,  46, 255 };
static constexpr SDL_Color kBorder       = { 58,  58,  58, 255 };
static constexpr SDL_Color kBorderLight  = { 72,  72,  72, 255 };
static constexpr SDL_Color kTextPrimary  = {232, 232, 232, 255 };
static constexpr SDL_Color kTextSecond   = {160, 160, 160, 255 };
static constexpr SDL_Color kTextMuted    = {100, 100, 100, 255 };
static constexpr SDL_Color kAccent       = { 79, 142, 247, 255 };
static constexpr SDL_Color kAccentDim    = { 40,  80, 160, 255 };
static constexpr SDL_Color kInColor      = { 34, 197,  94, 255 };
static constexpr SDL_Color kOutColor     = {249, 115,  22, 255 };
static constexpr SDL_Color kDanger       = {239,  68,  68, 255 };
static constexpr SDL_Color kSuccess      = { 34, 197,  94, 255 };
static constexpr SDL_Color kWarning      = {234, 179,   8, 255 };
static constexpr SDL_Color kSelectionBg  = { 79, 142, 247,  60 };
static constexpr SDL_Color kBlack        = {  0,   0,   0, 255 };
static constexpr SDL_Color kWhite        = {255, 255, 255, 255 };

// ─── Helpers ──────────────────────────────────────────────────────────────────

UI::UI() {}
UI::~UI() { shutdown(); }

bool UI::init(SDL_Renderer* /*renderer*/) {
    if (TTF_Init() < 0) return false;

    // Try common system fonts
    const char* fonts[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        nullptr
    };
    for (int i = 0; fonts[i]; ++i) {
        m_fontSm = TTF_OpenFont(fonts[i], 12);
        if (m_fontSm) {
            m_fontMd = TTF_OpenFont(fonts[i], 14);
            m_fontLg = TTF_OpenFont(fonts[i], 17);
            break;
        }
    }
    return m_fontSm != nullptr;
}

void UI::shutdown() {
    if (m_fontSm) { TTF_CloseFont(m_fontSm); m_fontSm = nullptr; }
    if (m_fontMd) { TTF_CloseFont(m_fontMd); m_fontMd = nullptr; }
    if (m_fontLg) { TTF_CloseFont(m_fontLg); m_fontLg = nullptr; }
    TTF_Quit();
}

// ─── Primitive helpers ────────────────────────────────────────────────────────

void UI::fillRect(SDL_Renderer* r, SDL_Rect rect, SDL_Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(r, &rect);
}

void UI::drawRect(SDL_Renderer* r, SDL_Rect rect, SDL_Color c, int thickness) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    for (int i = 0; i < thickness; ++i) {
        SDL_Rect inner = { rect.x+i, rect.y+i, rect.w-2*i, rect.h-2*i };
        SDL_RenderDrawRect(r, &inner);
    }
}

void UI::drawRoundedRect(SDL_Renderer* r, SDL_Rect rect, SDL_Color fill, SDL_Color border, int radius) {
    Uint32 fillC   = ((Uint32)fill.r   << 24) | ((Uint32)fill.g   << 16) | ((Uint32)fill.b   << 8) | fill.a;
    Uint32 borderC = ((Uint32)border.r << 24) | ((Uint32)border.g << 16) | ((Uint32)border.b << 8) | border.a;
    roundedBoxColor(r, rect.x, rect.y, rect.x+rect.w, rect.y+rect.h, radius, fillC);
    roundedRectangleColor(r, rect.x, rect.y, rect.x+rect.w, rect.y+rect.h, radius, borderC);
}

void UI::drawText(SDL_Renderer* r, TTF_Font* font, const std::string& text,
                  int x, int y, SDL_Color color, bool centerX, bool centerY) {
    if (!font || text.empty()) return;
    SDL_Surface* surf = TTF_RenderUTF8_Blended(font, text.c_str(), color);
    if (!surf) return;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(r, surf);
    if (tex) {
        SDL_Rect dst = { x, y, surf->w, surf->h };
        if (centerX) dst.x -= surf->w / 2;
        if (centerY) dst.y -= surf->h / 2;
        SDL_RenderCopy(r, tex, nullptr, &dst);
        SDL_DestroyTexture(tex);
    }
    SDL_FreeSurface(surf);
}

SDL_Rect UI::drawButton(SDL_Renderer* r, const std::string& label,
                        int x, int y, int w, int h,
                        SDL_Color bg, SDL_Color fg, SDL_Color border,
                        TTF_Font* font) {
    SDL_Rect rect = { x, y, w, h };
    drawRoundedRect(r, rect, bg, border, 5);
    TTF_Font* f = font ? font : m_fontMd;
    if (f && !label.empty()) {
        int tw, th;
        TTF_SizeUTF8(f, label.c_str(), &tw, &th);
        drawText(r, f, label, x + (w - tw) / 2, y + (h - th) / 2, fg);
    }
    return rect;
}

std::string UI::formatTime(double seconds) {
    if (seconds < 0 || std::isnan(seconds)) return "--:--:--.---";
    int h  = (int)(seconds / 3600);
    int m  = (int)((seconds - h * 3600) / 60);
    int s  = (int)(seconds) % 60;
    int ms = (int)std::round((seconds - std::floor(seconds)) * 1000);
    if (ms >= 1000) { ms = 0; s++; }
    std::ostringstream oss;
    oss << std::setfill('0')
        << std::setw(2) << h  << ":"
        << std::setw(2) << m  << ":"
        << std::setw(2) << s  << "."
        << std::setw(3) << ms;
    return oss.str();
}

double UI::timelineXToSeconds(int x, const SDL_Rect& bar, double duration) {
    if (bar.w <= 0 || duration <= 0) return 0.0;
    double ratio = (double)(x - bar.x) / bar.w;
    ratio = std::max(0.0, std::min(1.0, ratio));
    return ratio * duration;
}

int UI::secondsToTimelineX(double t, const SDL_Rect& bar, double duration) {
    if (duration <= 0) return bar.x;
    double ratio = t / duration;
    return bar.x + (int)(ratio * bar.w);
}

// ─── Event handling ───────────────────────────────────────────────────────────

bool UI::handleEvent(const SDL_Event& e, const AppState& state,
                     const UICallbacks& cb, const Layout& layout) {

    // Helper: is a point within the in/out handle grab zone on the timeline?
    auto nearHandle = [&](int mx, int my, double pt) -> bool {
        if (pt < 0 || !state.hasVideo || state.duration <= 0) return false;
        int hx = secondsToTimelineX(pt, m_timelineBar, state.duration);
        int barY = m_timelineBar.y;
        return (mx >= hx - 8 && mx <= hx + 8 && my >= barY - 22 && my <= barY + m_timelineBar.h);
    };

    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
        int mx = e.button.x, my = e.button.y;

        auto hit = [&](const SDL_Rect& r) {
            return mx >= r.x && mx < r.x+r.w && my >= r.y && my < r.y+r.h;
        };

        // ── Toolbar ──
        if (hit(m_btnOpen))  { if (cb.onOpenFile)        cb.onOpenFile();        return true; }

        // ── Controls bar ──
        if (hit(m_btnPlay))  { if (cb.onTogglePlayPause) cb.onTogglePlayPause(); return true; }
        if (hit(m_btnSkipB)) { if (cb.onSkip)            cb.onSkip(-5.0);        return true; }
        if (hit(m_btnSkipF)) { if (cb.onSkip)            cb.onSkip( 5.0);        return true; }
        if (hit(m_sliderVolume) && cb.onVolumeChange) {
            float v = float(mx - m_sliderVolume.x) / float(m_sliderVolume.w);
            v = v < 0.f ? 0.f : (v > 1.f ? 1.f : v);
            cb.onVolumeChange(v);
            return true;
        }

        // ── Timeline: in/out handle dragging (priority over seek) ──
        if (state.hasVideo && state.duration > 0 && hit(m_timelineBar) == false) {
            // handles extend above the bar — check them even outside bar rect
        }
        if (state.hasVideo && state.duration > 0) {
            if (nearHandle(mx, my, state.inPoint)) {
                m_draggingIn = true;
                return true;
            }
            if (nearHandle(mx, my, state.outPoint)) {
                m_draggingOut = true;
                return true;
            }
            if (hit(m_timelineBar)) {
                m_draggingTimeline = true;
                double t = timelineXToSeconds(mx, m_timelineBar, state.duration);
                if (cb.onSeek) cb.onSeek(t);
                return true;
            }
        }

        // ── Bottom bar — in/out controls ──
        if (hit(m_btnSetIn)) {
            if (m_editTarget == EditTarget::None) cb.onSetIn();
            return true;
        }
        if (hit(m_btnSetOut)) {
            if (m_editTarget == EditTarget::None) cb.onSetOut();
            return true;
        }
        // Click on timestamp to open editor
        if (state.inPoint >= 0 && hit(m_btnSetIn) && m_editTarget == EditTarget::None) {
            m_editTarget = EditTarget::In;
            m_editBuf    = formatTime(state.inPoint);
            SDL_StartTextInput();
            return true;
        }
        if (state.outPoint >= 0 && hit(m_btnSetOut) && m_editTarget == EditTarget::None) {
            m_editTarget = EditTarget::Out;
            m_editBuf    = formatTime(state.outPoint);
            SDL_StartTextInput();
            return true;
        }
        if (hit(m_btnClearIn))     { if (cb.onClearIn)  cb.onClearIn();              return true; }
        if (hit(m_btnClearOut))    { if (cb.onClearOut) cb.onClearOut();             return true; }
        if (hit(m_btnGoIn))        { if (cb.onGoToIn)   cb.onGoToIn();               return true; }
        if (hit(m_btnGoOut))       { if (cb.onGoToOut)  cb.onGoToOut();              return true; }
        if (hit(m_btnNudgeInB1f))  { if (cb.onNudgeIn)  cb.onNudgeIn(-1.0/30.0);    return true; }
        if (hit(m_btnNudgeInF1f))  { if (cb.onNudgeIn)  cb.onNudgeIn( 1.0/30.0);    return true; }
        if (hit(m_btnNudgeInB1s))  { if (cb.onNudgeIn)  cb.onNudgeIn(-1.0);         return true; }
        if (hit(m_btnNudgeInF1s))  { if (cb.onNudgeIn)  cb.onNudgeIn( 1.0);         return true; }
        if (hit(m_btnNudgeOutB1f)) { if (cb.onNudgeOut) cb.onNudgeOut(-1.0/30.0);   return true; }
        if (hit(m_btnNudgeOutF1f)) { if (cb.onNudgeOut) cb.onNudgeOut( 1.0/30.0);   return true; }
        if (hit(m_btnNudgeOutB1s)) { if (cb.onNudgeOut) cb.onNudgeOut(-1.0);        return true; }
        if (hit(m_btnNudgeOutF1s)) { if (cb.onNudgeOut) cb.onNudgeOut( 1.0);        return true; }
        if (hit(m_btnExtract))     { if (cb.onExtract)   cb.onExtract();             return true; }
        if (hit(m_btnQueueAdd))    { if (cb.onQueueAdd)  cb.onQueueAdd();            return true; }
        if (hit(m_btnRunQueue))    { if (cb.onRunQueue)  cb.onRunQueue();            return true; }
        for (int i = 0; i < (int)m_btnQueueRemove.size(); ++i) {
            if (hit(m_btnQueueRemove[i])) {
                if (cb.onQueueRemove) cb.onQueueRemove(i);
                return true;
            }
        }
        for (int i = 0; i < (int)m_btnQueueGpu.size(); ++i) {
            if (hit(m_btnQueueGpu[i]) && cb.onQueueJobGpuChange &&
                !state.gpuDevices.empty()) {
                // Cycle to next detected GPU
                const auto& devs = state.gpuDevices;
                int cur = 0;
                for (int j = 0; j < (int)devs.size(); ++j)
                    if (devs[j].path == state.extractQueue[i].gpu.path) { cur = j; break; }
                cb.onQueueJobGpuChange(i, devs[(cur + 1) % devs.size()]);
                return true;
            }
        }

        // ── Encode mode buttons ──
        if (hit(m_btnReEncode) && cb.onEncodeModeChange) {
            static const EncodeMode kModeOrder[] = {
                EncodeMode::StreamCopy, EncodeMode::SoftwareH264,
                EncodeMode::SoftwareHEVC, EncodeMode::VaapiH264, EncodeMode::VaapiHEVC
            };
            int modeW = 86, btnGap = 5, startX = 12;
            for (int i = 0; i < 5; ++i) {
                SDL_Rect r2 = { startX + i*(modeW+btnGap), m_btnReEncode.y, modeW, m_btnReEncode.h };
                if (mx >= r2.x && mx < r2.x+r2.w && my >= r2.y && my < r2.y+r2.h) {
                    cb.onEncodeModeChange(kModeOrder[i]);
                    return true;
                }
            }
        }

        // ── Output format buttons ──
        if (hit(m_btnFormat) && cb.onOutputFormatChange) {
            static const OutputFormat kFmtOrder[] = {
                OutputFormat::MP4, OutputFormat::MKV, OutputFormat::MOV
            };
            int fmtW = 52, btnGap = 5;
            for (int i = 0; i < 3; ++i) {
                SDL_Rect r2 = { m_btnFormat.x + i*(fmtW+btnGap), m_btnFormat.y, fmtW, m_btnFormat.h };
                if (mx >= r2.x && mx < r2.x+r2.w && my >= r2.y && my < r2.y+r2.h) {
                    cb.onOutputFormatChange(kFmtOrder[i]);
                    return true;
                }
            }
        }

        // ── Quality slider ──
        if (hit(m_sliderQuality) && cb.onQualityChange) {
            float frac = float(mx - m_sliderQuality.x) / float(m_sliderQuality.w);
            frac = frac < 0.f ? 0.f : (frac > 1.f ? 1.f : frac);
            cb.onQualityChange(28 - int(frac * 18.f + 0.5f));
            return true;
        }

        // ── Low Power toggle ──
        if (hit(m_btnLowPower) && cb.onLowPowerChange) {
            cb.onLowPowerChange(!state.lowPower);
            return true;
        }

        // ── GPU device selector ──
        for (int i = 0; i < (int)m_btnVaapiDevice.size(); ++i) {
            if (hit(m_btnVaapiDevice[i]) && cb.onGpuDeviceChange) {
                cb.onGpuDeviceChange(state.gpuDevices[i]);
                return true;
            }
        }
    }

    if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
        m_draggingTimeline = false;
        m_draggingIn       = false;
        m_draggingOut      = false;
    }

    if (e.type == SDL_MOUSEMOTION && state.hasVideo && state.duration > 0) {
        int mx = e.motion.x;
        double t = timelineXToSeconds(mx, m_timelineBar, state.duration);
        if (m_draggingIn  && cb.onSetInTime)  { cb.onSetInTime(t);  return true; }
        if (m_draggingOut && cb.onSetOutTime) { cb.onSetOutTime(t); return true; }
        if (m_draggingTimeline && cb.onSeek)  { cb.onSeek(t);       return true; }
    }

    // ── Inline text editor for in/out point timestamps ────────────────────────
    if (m_editTarget != EditTarget::None) {
        if (e.type == SDL_TEXTINPUT) {
            // Only allow digits, colon, dot
            for (const char* p = e.text.text; *p; ++p) {
                char c = *p;
                if ((c >= '0' && c <= '9') || c == ':' || c == '.')
                    m_editBuf += c;
            }
            return true;
        }
        if (e.type == SDL_KEYDOWN) {
            SDL_Keycode k = e.key.keysym.sym;
            if (k == SDLK_BACKSPACE && !m_editBuf.empty()) {
                m_editBuf.pop_back();
                return true;
            }
            if (k == SDLK_ESCAPE) {
                m_editTarget = EditTarget::None;
                SDL_StopTextInput();
                return true;
            }
            if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
                // Parse HH:MM:SS.mmm or MM:SS.mmm or SS.mmm
                double t = -1.0;
                int h = 0, m = 0; float s = 0.f;
                if (std::sscanf(m_editBuf.c_str(), "%d:%d:%f", &h, &m, &s) == 3)
                    t = h*3600.0 + m*60.0 + s;
                else if (std::sscanf(m_editBuf.c_str(), "%d:%f", &m, &s) == 2)
                    t = m*60.0 + s;
                else if (std::sscanf(m_editBuf.c_str(), "%f", &s) == 1)
                    t = s;
                if (t >= 0) {
                    if (m_editTarget == EditTarget::In  && cb.onSetInTime)  cb.onSetInTime(t);
                    if (m_editTarget == EditTarget::Out && cb.onSetOutTime) cb.onSetOutTime(t);
                }
                m_editTarget = EditTarget::None;
                SDL_StopTextInput();
                return true;
            }
            return true;
        }
    }

    return false;
}

// ─── Draw ─────────────────────────────────────────────────────────────────────

void UI::draw(SDL_Renderer* r, const AppState& state, const Layout& layout) {
    drawToolbar(r, state, layout);
    drawTimeline(r, state, layout);
    drawControls(r, state, layout);
    drawExportBar(r, state, layout);
    drawStatusToast(r, state, layout.windowW, layout.windowH);
}

// ─── Toolbar ──────────────────────────────────────────────────────────────────

void UI::drawToolbar(SDL_Renderer* r, const AppState& state, const Layout& layout) {
    int W = layout.windowW;
    SDL_Rect bar = { 0, 0, W, Layout::kToolbarH };
    fillRect(r, bar, kBgSecondary);
    // Bottom border
    SDL_SetRenderDrawColor(r, kBorder.r, kBorder.g, kBorder.b, 255);
    SDL_RenderDrawLine(r, 0, Layout::kToolbarH-1, W, Layout::kToolbarH-1);

    // App title
    drawText(r, m_fontLg, "ClipMaker", 16, (Layout::kToolbarH - 17) / 2, kAccent);

    // Open button (right side of title area)
    m_btnOpen = drawButton(r, "Open Video", 130, 8, 100, 28,
                           kAccent, kWhite, kAccent, m_fontSm);

    // Video info (right side)
    if (state.hasVideo) {
        std::string info;
        if (state.videoW > 0)
            info += std::to_string(state.videoW) + "x" + std::to_string(state.videoH);
        if (state.fps > 0) {
            if (!info.empty()) info += "  ";
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(2) << state.fps << " fps";
            info += oss.str();
        }
        if (!info.empty())
            drawText(r, m_fontSm, info, W - 200, (Layout::kToolbarH - 12) / 2, kTextSecond);
    }
}

// ─── Timeline ─────────────────────────────────────────────────────────────────

void UI::drawTimeline(SDL_Renderer* r, const AppState& state, const Layout& layout) {
    int W  = layout.windowW;
    int Y  = layout.timelineRect.y;
    int H  = layout.timelineRect.h;

    fillRect(r, layout.timelineRect, kBgPrimary);

    // Time labels
    drawText(r, m_fontSm, formatTime(state.currentTime), 12, Y + 6, kTextSecond);
    std::string durStr = "/ " + formatTime(state.duration);
    drawText(r, m_fontSm, durStr, 130, Y + 6, kTextMuted);

    // Clip duration label
    if (state.inPoint >= 0 && state.outPoint > state.inPoint) {
        std::string clipStr = "Clip: " + formatTime(state.outPoint - state.inPoint);
        int tw, th; TTF_SizeUTF8(m_fontSm, clipStr.c_str(), &tw, &th);
        drawText(r, m_fontSm, clipStr, W - tw - 12, Y + 6, kAccent);
    }

    // Timeline bar — positioned to leave room above for handle flags
    int barX = 12, barY = Y + H - 18, barW = W - 24, barH = 10;
    m_timelineBar = { barX, barY, barW, barH };

    // Background track
    drawRoundedRect(r, m_timelineBar, kBgTertiary, kBorder, 4);

    if (state.hasVideo && state.duration > 0) {
        // Selection region
        if (state.inPoint >= 0 && state.outPoint > state.inPoint) {
            int selX = secondsToTimelineX(state.inPoint,  m_timelineBar, state.duration);
            int selW = secondsToTimelineX(state.outPoint, m_timelineBar, state.duration) - selX;
            SDL_Rect selRect = { selX, barY, selW, barH };
            SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
            fillRect(r, selRect, kSelectionBg);
            SDL_SetRenderDrawColor(r, kAccent.r, kAccent.g, kAccent.b, 120);
            SDL_RenderDrawRect(r, &selRect);
            SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
        }

        // Played portion
        int playX = secondsToTimelineX(state.currentTime, m_timelineBar, state.duration);
        if (playX > barX) {
            SDL_Rect played = { barX, barY, playX - barX, barH };
            SDL_Color dimAccent = { 50, 100, 180, 255 };
            drawRoundedRect(r, played, dimAccent, dimAccent, 4);
        }

        // In marker — vertical line + downward-pointing handle above bar
        if (state.inPoint >= 0) {
            int ix = secondsToTimelineX(state.inPoint, m_timelineBar, state.duration);
            SDL_SetRenderDrawColor(r, kInColor.r, kInColor.g, kInColor.b, 255);
            SDL_RenderDrawLine(r, ix, barY - 20, ix, barY + barH);
            // Handle triangle pointing down onto bar
            Sint16 hvx[3] = { (Sint16)(ix-7), (Sint16)(ix+7), (Sint16)ix };
            Sint16 hvy[3] = { (Sint16)(barY-20), (Sint16)(barY-20), (Sint16)(barY-8) };
            filledPolygonColor(r, hvx, hvy, 3,
                ((Uint32)kInColor.r<<24)|((Uint32)kInColor.g<<16)|((Uint32)kInColor.b<<8)|255);
            // Timecode tooltip: always show when dragging, otherwise show "I" label
            if (m_draggingIn) {
                std::string tc = formatTime(state.inPoint);
                int tw, th; TTF_SizeUTF8(m_fontSm, tc.c_str(), &tw, &th);
                int tx = std::max(barX, std::min(ix - tw/2, barX + barW - tw));
                SDL_Rect bg = { tx - 3, barY - 38, tw + 6, th + 2 };
                fillRect(r, bg, SDL_Color{20,60,30,230});
                drawRect(r, bg, kInColor);
                drawText(r, m_fontSm, tc, tx, barY - 37, kInColor);
            } else {
                drawText(r, m_fontSm, "I", ix - 4, barY - 20, kInColor);
            }
        }

        // Out marker
        if (state.outPoint >= 0) {
            int ox = secondsToTimelineX(state.outPoint, m_timelineBar, state.duration);
            SDL_SetRenderDrawColor(r, kOutColor.r, kOutColor.g, kOutColor.b, 255);
            SDL_RenderDrawLine(r, ox, barY - 20, ox, barY + barH);
            Sint16 hvx[3] = { (Sint16)(ox-7), (Sint16)(ox+7), (Sint16)ox };
            Sint16 hvy[3] = { (Sint16)(barY-20), (Sint16)(barY-20), (Sint16)(barY-8) };
            filledPolygonColor(r, hvx, hvy, 3,
                ((Uint32)kOutColor.r<<24)|((Uint32)kOutColor.g<<16)|((Uint32)kOutColor.b<<8)|255);
            if (m_draggingOut) {
                std::string tc = formatTime(state.outPoint);
                int tw, th; TTF_SizeUTF8(m_fontSm, tc.c_str(), &tw, &th);
                int tx = std::max(barX, std::min(ox - tw/2, barX + barW - tw));
                SDL_Rect bg = { tx - 3, barY - 38, tw + 6, th + 2 };
                fillRect(r, bg, SDL_Color{60,35,10,230});
                drawRect(r, bg, kOutColor);
                drawText(r, m_fontSm, tc, tx, barY - 37, kOutColor);
            } else {
                drawText(r, m_fontSm, "O", ox - 4, barY - 20, kOutColor);
            }
        }

        // Playhead
        int px = secondsToTimelineX(state.currentTime, m_timelineBar, state.duration);
        SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
        SDL_RenderDrawLine(r, px, barY - 4, px, barY + barH + 4);
        Sint16 dvx[4] = { (Sint16)px, (Sint16)(px+5), (Sint16)px, (Sint16)(px-5) };
        Sint16 dvy[4] = { (Sint16)(barY-10), (Sint16)(barY-5), (Sint16)barY, (Sint16)(barY-5) };
        filledPolygonColor(r, dvx, dvy, 4, 0xFFFFFFFF);
    }
}

// ─── Controls ─────────────────────────────────────────────────────────────────

void UI::drawControls(SDL_Renderer* r, const AppState& state, const Layout& layout) {
    int W = layout.windowW;
    int Y = layout.controlsRect.y;
    int H = layout.controlsRect.h;

    fillRect(r, layout.controlsRect, kBgSecondary);
    SDL_SetRenderDrawColor(r, kBorder.r, kBorder.g, kBorder.b, 255);
    SDL_RenderDrawLine(r, 0, Y, W, Y);

    int cy = Y + H / 2;
    int bh = 30, bw;
    int x = 12;

    // ── Skip back ──
    bw = 32;
    m_btnSkipB = drawButton(r, "<<", x, cy - bh/2, bw, bh,
                            kBgTertiary, kTextSecond, kBorder, m_fontSm);
    x += bw + 6;

    // ── Play/Pause ──
    bw = 44;
    m_btnPlay = drawButton(r, state.isPlaying ? "||" : ">", x, cy - bh/2, bw, bh,
                           SDL_Color{60,60,80,255}, kWhite, kAccentDim, m_fontLg);
    x += bw + 6;

    // ── Skip forward ──
    bw = 32;
    m_btnSkipF = drawButton(r, ">>", x, cy - bh/2, bw, bh,
                            kBgTertiary, kTextSecond, kBorder, m_fontSm);
    x += bw + 20;

    // ── Volume slider ──
    drawText(r, m_fontSm, "Vol", x, cy - 6, kTextMuted);
    x += 28;
    int volW = 100;
    SDL_Rect volTrack = { x, cy - 1, volW, 3 };
    fillRect(r, volTrack, kBorder);
    int volFill = (int)(state.volume * volW);
    SDL_Rect volFilled = { x, cy - 1, volFill, 3 };
    fillRect(r, volFilled, kAccent);
    int volThumbX = x + volFill - 5;
    SDL_Rect volThumb = { volThumbX, cy - 6, 10, 13 };
    fillRect(r, volThumb, kAccent);
    drawRect(r, volThumb, kWhite);
    m_sliderVolume = { x, cy - 8, volW, 16 };
}

// ─── Export bar ───────────────────────────────────────────────────────────────

void UI::drawExportBar(SDL_Renderer* r, const AppState& state, const Layout& layout) {
    int W = layout.windowW;
    int Y = layout.exportRect.y;
    int H = layout.exportRect.h;

    fillRect(r, layout.exportRect, kBgPrimary);
    SDL_SetRenderDrawColor(r, kBorder.r, kBorder.g, kBorder.b, 255);
    SDL_RenderDrawLine(r, 0, Y, W, Y);

    bool reEncode = (state.encodeMode != EncodeMode::StreamCopy);
    int btnH = 26, btnGap = 5;
    int startX = 12;

    // ── Row 1: In/Out nudge + edit + set + clear  (always visible) ─────────────
    int row1Y = Y + 20;   // top of buttons in this row
    int n2W = 26, n1W = 22, mainW = 142, clearW = 18, gap = 3;

    // In point group
    int ix = startX;
    m_btnNudgeInB1s = drawButton(r, "<<", ix, row1Y, n2W, btnH, kBgTertiary, kInColor, kBorder, m_fontSm);
    ix += n2W + gap;
    m_btnNudgeInB1f = drawButton(r, "<",  ix, row1Y, n1W, btnH, kBgTertiary, kInColor, kBorder, m_fontSm);
    ix += n1W + gap;
    SDL_Color inBg  = (m_editTarget == EditTarget::In) ? SDL_Color{10,80,40,255} : SDL_Color{20,60,30,255};
    SDL_Color inBdr = (m_editTarget == EditTarget::In) ? kInColor : SDL_Color{30,90,45,255};
    std::string inLabel = (m_editTarget == EditTarget::In)
        ? ("In  " + m_editBuf + "_")
        : ("In  " + (state.inPoint >= 0 ? formatTime(state.inPoint) : "--:--:--.---"));
    m_btnSetIn = drawButton(r, inLabel, ix, row1Y, mainW, btnH, inBg, kInColor, inBdr, m_fontSm);
    ix += mainW + gap;
    m_btnNudgeInF1f = drawButton(r, ">",  ix, row1Y, n1W, btnH, kBgTertiary, kInColor, kBorder, m_fontSm);
    ix += n1W + gap;
    m_btnNudgeInF1s = drawButton(r, ">>", ix, row1Y, n2W, btnH, kBgTertiary, kInColor, kBorder, m_fontSm);
    ix += n2W + gap;
    m_btnClearIn    = drawButton(r, "x",  ix, row1Y, clearW, btnH, kBgTertiary, kDanger, kBorder, m_fontSm);
    ix += clearW + 20;

    // Out point group
    m_btnNudgeOutB1s = drawButton(r, "<<", ix, row1Y, n2W, btnH, kBgTertiary, kOutColor, kBorder, m_fontSm);
    ix += n2W + gap;
    m_btnNudgeOutB1f = drawButton(r, "<",  ix, row1Y, n1W, btnH, kBgTertiary, kOutColor, kBorder, m_fontSm);
    ix += n1W + gap;
    SDL_Color outBg  = (m_editTarget == EditTarget::Out) ? SDL_Color{80,40,10,255} : SDL_Color{60,35,10,255};
    SDL_Color outBdr = (m_editTarget == EditTarget::Out) ? kOutColor : SDL_Color{90,50,15,255};
    std::string outLabel = (m_editTarget == EditTarget::Out)
        ? ("Out  " + m_editBuf + "_")
        : ("Out  " + (state.outPoint >= 0 ? formatTime(state.outPoint) : "--:--:--.---"));
    m_btnSetOut = drawButton(r, outLabel, ix, row1Y, mainW, btnH, outBg, kOutColor, outBdr, m_fontSm);
    ix += mainW + gap;
    m_btnNudgeOutF1f = drawButton(r, ">",  ix, row1Y, n1W, btnH, kBgTertiary, kOutColor, kBorder, m_fontSm);
    ix += n1W + gap;
    m_btnNudgeOutF1s = drawButton(r, ">>", ix, row1Y, n2W, btnH, kBgTertiary, kOutColor, kBorder, m_fontSm);
    ix += n2W + gap;
    m_btnClearOut    = drawButton(r, "x",  ix, row1Y, clearW, btnH, kBgTertiary, kDanger, kBorder, m_fontSm);

    // Go-to buttons
    m_btnGoIn  = drawButton(r, "Go In",  ix + clearW + 16,      row1Y, 56, btnH, kBgTertiary, kTextSecond, kBorder, m_fontSm);
    m_btnGoOut = drawButton(r, "Go Out", ix + clearW + 16 + 60, row1Y, 56, btnH, kBgTertiary, kTextSecond, kBorder, m_fontSm);

    // Queue buttons (right side of row 1)
    bool canQueue = state.hasVideo && state.inPoint >= 0 &&
                    state.outPoint > state.inPoint && !state.extracting && !state.queueRunning;
    SDL_Color qaBg  = canQueue ? SDL_Color{40,110,60,255} : SDL_Color{40,40,50,255};
    SDL_Color qaFg  = canQueue ? kWhite : kTextMuted;
    SDL_Color qaBdr = canQueue ? SDL_Color{60,160,80,255} : kBorder;
    m_btnQueueAdd = drawButton(r, "+ Queue", W - 230, row1Y, 100, btnH, qaBg, qaFg, qaBdr, m_fontSm);

    bool canRun = !state.extractQueue.empty() && !state.queueRunning && !state.extracting;
    SDL_Color rnBg  = canRun ? SDL_Color{50,90,200,255} : SDL_Color{40,40,50,255};
    SDL_Color rnFg  = canRun ? kWhite : kTextMuted;
    SDL_Color rnBdr = canRun ? kAccent : kBorder;
    m_btnRunQueue = drawButton(r, "Run Queue", W - 122, row1Y, 110, btnH, rnBg, rnFg, rnBdr, m_fontSm);

    // Extract immediately (small button, active only when queue empty)
    m_btnExtract = { 0, 0, 0, 0 };  // hidden — queue model replaces immediate extract

    // ── Encode mode row (always visible — mode picker) ────────────────────────
    int row2Y = Y + 56;
    struct ModeBtn { EncodeMode mode; const char* label; };
    static const ModeBtn kModes[] = {
        { EncodeMode::StreamCopy,   "Stream Copy" },
        { EncodeMode::SoftwareH264, "SW H.264"    },
        { EncodeMode::SoftwareHEVC, "SW H.265"    },
        { EncodeMode::VaapiH264,    "GPU H.264"   },
        { EncodeMode::VaapiHEVC,    "GPU H.265"   },
    };
    int modeW = 86;
    for (int i = 0; i < 5; ++i) {
        bool active = (state.encodeMode == kModes[i].mode);
        SDL_Color bg  = active ? SDL_Color{50,90,200,255} : kBgTertiary;
        SDL_Color fg  = active ? kWhite : kTextSecond;
        SDL_Color bdr = active ? kAccent : kBorder;
        SDL_Rect btn = drawButton(r, kModes[i].label,
                                  startX + i*(modeW+btnGap), row2Y,
                                  modeW, btnH, bg, fg, bdr, m_fontSm);
        if (i == 0) m_btnReEncode = { btn.x, btn.y, (modeW+btnGap)*5, btnH };
        (void)btn;
    }

    // ── Format + Quality + LowPower (re-encode modes only) ───────────────────
    if (reEncode) {
        int row3Y = Y + 92;

        // Format
        struct FmtBtn { OutputFormat fmt; const char* label; };
        static const FmtBtn kFmts[] = {
            { OutputFormat::MP4, "MP4" },
            { OutputFormat::MKV, "MKV" },
            { OutputFormat::MOV, "MOV" },
        };
        int fmtW = 52;
        drawText(r, m_fontSm, "Format:", startX, row3Y + 7, kTextMuted);
        int fmtX = startX + 58;
        for (int i = 0; i < 3; ++i) {
            bool active = (state.outputFormat == kFmts[i].fmt);
            SDL_Color bg  = active ? SDL_Color{40,110,60,255} : kBgTertiary;
            SDL_Color fg  = active ? kWhite : kTextSecond;
            SDL_Color bdr = active ? SDL_Color{60,160,80,255} : kBorder;
            SDL_Rect btn = drawButton(r, kFmts[i].label,
                                      fmtX + i*(fmtW+btnGap), row3Y,
                                      fmtW, btnH, bg, fg, bdr, m_fontSm);
            if (i == 0) m_btnFormat = { btn.x, btn.y, (fmtW+btnGap)*3, btnH };
            (void)btn;
        }

        // Quality slider
        static constexpr int kQMin = 10, kQMax = 28;
        int sliderX = fmtX + 3*(fmtW+btnGap) + 80;
        int sliderW = 150;
        int sliderY = row3Y + btnH/2 - 1;
        m_sliderQuality = { sliderX, sliderY - 8, sliderW, 16 };
        drawText(r, m_fontSm, "Quality:", sliderX - 58, row3Y + 7, kTextMuted);
        SDL_Rect track = { sliderX, sliderY, sliderW, 3 };
        fillRect(r, track, kBorder);
        float qFrac = float(kQMax - state.encodeQuality) / float(kQMax - kQMin);
        SDL_Rect qfill = { sliderX, sliderY, int(sliderW * qFrac), 3 };
        fillRect(r, qfill, kAccent);
        int thumbX = sliderX + int(sliderW * qFrac) - 5;
        SDL_Rect thumb = { thumbX, sliderY - 5, 10, 13 };
        fillRect(r, thumb, kAccent);
        drawRect(r, thumb, kWhite);
        drawText(r, m_fontSm, "Fastest", sliderX,                   row3Y + btnH + 2, kTextMuted);
        drawText(r, m_fontSm, "Best",    sliderX + sliderW - 24,    row3Y + btnH + 2, kTextMuted);
        drawText(r, m_fontSm, "QP " + std::to_string(state.encodeQuality),
                 sliderX + sliderW/2 - 12, row3Y + btnH + 2, kTextSecond);

        // Low Power — VAAPI-only, hidden for NVIDIA
        bool gpuMode  = (state.encodeMode == EncodeMode::VaapiH264 ||
                         state.encodeMode == EncodeMode::VaapiHEVC);
        bool isNvidia = (state.selectedGpu.vendor == GpuVendor::NVIDIA);
        m_btnLowPower = {};
        if (!isNvidia && state.selectedGpu.supportsEncode) {
            int lpX = sliderX + sliderW + 20;
            SDL_Color lpBg  = (state.lowPower && gpuMode) ? SDL_Color{160,80,20,255} : kBgTertiary;
            SDL_Color lpFg  = (state.lowPower && gpuMode) ? kWhite : (gpuMode ? kTextSecond : kTextMuted);
            SDL_Color lpBdr = (state.lowPower && gpuMode) ? SDL_Color{220,120,40,255} : kBorder;
            m_btnLowPower = drawButton(r, "Low Power", lpX, row3Y, 84, btnH,
                                       lpBg, lpFg, lpBdr, m_fontSm);
        }

        // ── GPU device selector ────────────────────────────────────────
        if (gpuMode && !state.gpuDevices.empty()) {
            int row4Y = Y + 140;
            drawText(r, m_fontSm, "GPU:", startX, row4Y + 7, kTextMuted);
            m_btnVaapiDevice.clear();
            int devX = startX + 44;
            for (int i = 0; i < (int)state.gpuDevices.size(); ++i) {
                const GpuDevice& dev = state.gpuDevices[i];
                bool active  = (dev.path == state.selectedGpu.path);
                bool canEnc  = dev.supportsEncode;
                SDL_Color bg  = !canEnc  ? SDL_Color{30,20,20,255}
                              : active   ? SDL_Color{50,90,200,255} : kBgTertiary;
                SDL_Color fg  = !canEnc  ? SDL_Color{180,60,60,255}
                              : active   ? kWhite : kTextSecond;
                SDL_Color bdr = !canEnc  ? SDL_Color{80,40,40,255}
                              : active   ? kAccent : kBorder;
                std::string label = dev.label;
                if (!canEnc) {
                    if (label.size() > 16) label = label.substr(0, 13) + "...";
                    label += " (no enc)";
                } else {
                    if (label.size() > 22) label = label.substr(0, 19) + "...";
                }
                SDL_Rect btn = drawButton(r, label, devX + i * 196, row4Y,
                                          190, btnH, bg, fg, bdr, m_fontSm);
                m_btnVaapiDevice.push_back(btn);
            }
        } else {
            m_btnVaapiDevice.clear();
        }
    } else {
        m_btnVaapiDevice.clear();
    }

    // Last output path + elapsed time
    if (!state.lastOutputPath.empty() && !state.extracting && !state.queueRunning) {
        std::string msg = "Saved: " + state.lastOutputPath;
        if ((int)msg.size() > 72) msg = "Saved: ..." + msg.substr(msg.size() - 69);
        if (state.lastExtractElapsedSec > 0.0) {
            char timebuf[32];
            double e = state.lastExtractElapsedSec;
            if (e >= 60.0)
                std::snprintf(timebuf, sizeof(timebuf), "  [%dm %ds]",
                              (int)(e / 60), (int)e % 60);
            else
                std::snprintf(timebuf, sizeof(timebuf), "  [%.1fs]", e);
            msg += timebuf;
        }
        drawText(r, m_fontSm, msg, startX, Y + H - 6, kSuccess);
    }
}

// ─── Queue panel ──────────────────────────────────────────────────────────────

void UI::drawQueuePanel(SDL_Renderer* r, const AppState& state, const Layout& layout) {
    const SDL_Rect& rect = layout.queueRect;
    if (rect.h <= 0) return;

    int X = rect.x, Y = rect.y, W = rect.w;
    const int rowH    = Layout::kQueueRowH;
    const int startX  = 12;
    const int gpuBtnW = 54;
    const int gpuColX = W - 80;   // left edge of GPU button column
    const int remColX = W - 22;   // remove button

    // Background + top border
    SDL_SetRenderDrawColor(r, 28, 28, 32, 255);
    SDL_RenderFillRect(r, &rect);
    SDL_SetRenderDrawColor(r, kBorderLight.r, kBorderLight.g, kBorderLight.b, 255);
    SDL_RenderDrawLine(r, X, Y, X + W, Y);

    // Header
    drawText(r, m_fontSm, "Queue",       startX,        Y + 5, kTextMuted);
    drawText(r, m_fontSm, "In",          startX + 70,   Y + 5, kTextMuted);
    drawText(r, m_fontSm, "Out",         startX + 190,  Y + 5, kTextMuted);
    drawText(r, m_fontSm, "Output file", startX + 310,  Y + 5, kTextMuted);
    drawText(r, m_fontSm, "GPU",         gpuColX,       Y + 5, kTextMuted);

    // Separator under header
    SDL_SetRenderDrawColor(r, kBorder.r, kBorder.g, kBorder.b, 255);
    SDL_RenderDrawLine(r, X + startX, Y + Layout::kQueueHdrH - 2,
                          X + W - startX, Y + Layout::kQueueHdrH - 2);

    int totalJobs = (int)state.extractQueue.size();
    m_btnQueueRemove.resize(totalJobs);
    m_btnQueueGpu.resize(totalJobs);

    for (int i = 0; i < totalJobs; ++i) {
        const auto& job = state.extractQueue[i];
        bool running = state.queueRunning && (i == state.queueIndex);
        int rowY = Y + Layout::kQueueHdrH + i * rowH;

        // Row highlight for running job
        if (running) {
            SDL_SetRenderDrawColor(r, 40, 60, 100, 255);
            SDL_Rect hi = { X, rowY, W, rowH };
            SDL_RenderFillRect(r, &hi);
        }

        SDL_Color fg = running ? kAccent : kTextSecond;

        // # column
        drawText(r, m_fontSm, std::to_string(i + 1) + ".", startX + 8, rowY + 3, fg);

        // In / Out points
        drawText(r, m_fontSm, formatTime(job.inPoint),  startX + 70,  rowY + 3, fg);
        drawText(r, m_fontSm, formatTime(job.outPoint), startX + 190, rowY + 3, fg);

        // Output filename (truncated to leave room for GPU button + remove)
        std::string fname = job.outputPath;
        size_t sl = fname.rfind('/');
        if (sl != std::string::npos) fname = fname.substr(sl + 1);
        int maxNameW = gpuColX - (startX + 310) - 10;
        int maxChars = maxNameW / 7;
        if (maxChars < 4) maxChars = 4;
        if ((int)fname.size() > maxChars)
            fname = fname.substr(0, maxChars - 3) + "...";
        drawText(r, m_fontSm, fname, startX + 310, rowY + 3, fg);

        // GPU button — vendor-coloured, click cycles to next GPU
        const char* gpuShort = "GPU";
        SDL_Color gpuBg, gpuFg, gpuBdr;
        if (!job.gpu.supportsEncode &&
            (job.encodeMode == EncodeMode::VaapiH264 ||
             job.encodeMode == EncodeMode::VaapiHEVC)) {
            // Encode job routed to a decode-only GPU — flag it red
            gpuShort = "NO ENC";
            gpuBg  = {100, 20, 20, 255}; gpuFg = {255, 80, 80, 255};
            gpuBdr = {180, 40, 40, 255};
        } else switch (job.gpu.vendor) {
            case GpuVendor::AMD:
                gpuShort = "AMD";
                gpuBg  = { 70, 25, 10, 255}; gpuFg = {220,120, 60, 255};
                gpuBdr = {120, 50, 20, 255};
                break;
            case GpuVendor::NVIDIA:
                gpuShort = "NV";
                gpuBg  = { 10, 60, 20, 255}; gpuFg = { 80,200,100, 255};
                gpuBdr = { 30,120, 50, 255};
                break;
            case GpuVendor::Intel:
                gpuShort = "Intel";
                gpuBg  = { 10, 30, 70, 255}; gpuFg = { 80,140,220, 255};
                gpuBdr = { 30, 70,150, 255};
                break;
            default:
                gpuBg = kBgTertiary; gpuFg = kTextSecond; gpuBdr = kBorder;
                break;
        }
        if (!state.queueRunning) {
            m_btnQueueGpu[i] = drawButton(r, gpuShort, gpuColX, rowY + 2,
                                           gpuBtnW, 16, gpuBg, gpuFg, gpuBdr, m_fontSm);
        } else {
            // Show static label while running (no button interaction)
            drawButton(r, gpuShort, gpuColX, rowY + 2,
                       gpuBtnW, 16, gpuBg, gpuFg, gpuBdr, m_fontSm);
            m_btnQueueGpu[i] = { 0, 0, 0, 0 };
        }

        // Remove button (disabled while queue is running)
        if (!state.queueRunning) {
            m_btnQueueRemove[i] = drawButton(r, "x", remColX, rowY + 2, 16, 16,
                                             kBgTertiary, kDanger, kBorder, m_fontSm);
        } else {
            m_btnQueueRemove[i] = { 0, 0, 0, 0 };
        }
    }
}

// ─── Progress overlay ─────────────────────────────────────────────────────────

void UI::drawProgressOverlay(SDL_Renderer* r, const AppState& state, int winW, int winH) {
    // Dim background
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 180);
    SDL_Rect full = { 0, 0, winW, winH };
    SDL_RenderFillRect(r, &full);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);

    int totalJobs = (int)state.extractQueue.size();
    bool isQueue  = state.queueRunning && totalJobs > 0;
    int  jobNum   = state.queueIndex + 1;  // 1-based

    // Box — taller when showing queue info
    int bw = 460, bh = isQueue ? 170 : 140;
    SDL_Rect box = { (winW - bw) / 2, (winH - bh) / 2, bw, bh };
    drawRoundedRect(r, box, kBgSecondary, kBorderLight, 10);

    // Title
    std::string title = isQueue
        ? ("Clip " + std::to_string(jobNum) + " of " + std::to_string(totalJobs))
        : "Extracting Clip...";
    drawText(r, m_fontLg, title, box.x + bw/2, box.y + 18, kTextPrimary, true, false);

    // Output filename (truncated)
    if (isQueue && jobNum-1 < totalJobs) {
        const std::string& outPath = state.extractQueue[jobNum-1].outputPath;
        std::string fname = outPath;
        size_t sl = fname.rfind('/');
        if (sl != std::string::npos) fname = fname.substr(sl+1);
        if ((int)fname.size() > 52) fname = "..." + fname.substr(fname.size()-49);
        drawText(r, m_fontSm, fname, box.x + bw/2, box.y + 40, kTextSecond, true, false);
    }

    // Progress bar track
    int trackX = box.x + 24, trackY = box.y + (isQueue ? 64 : 56), trackW = bw - 48, trackH = 14;
    SDL_Rect track = { trackX, trackY, trackW, trackH };
    drawRoundedRect(r, track, kBgTertiary, kBorder, 5);

    // Fill
    int fillW = (int)(state.extractProgress / 100.0f * trackW);
    if (fillW > 0) {
        SDL_Rect fill = { trackX, trackY, fillW, trackH };
        drawRoundedRect(r, fill, kAccent, kAccent, 5);
    }

    // Percent + timecode
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1) << state.extractProgress << "%";
    if (state.extractCurrentSec > 0)
        oss << "  —  " << formatTime(state.extractCurrentSec);
    drawText(r, m_fontSm, oss.str(), box.x + bw/2, trackY + trackH + 8,
             kTextSecond, true, false);

    // Queue item list (remaining)
    if (isQueue && totalJobs > 1) {
        int listY = trackY + trackH + 28;
        for (int i = 0; i < totalJobs && listY < box.y + bh - 10; ++i) {
            const std::string& p = state.extractQueue[i].outputPath;
            std::string fname = p;
            size_t sl = fname.rfind('/');
            if (sl != std::string::npos) fname = fname.substr(sl+1);
            if ((int)fname.size() > 48) fname = "..." + fname.substr(fname.size()-45);
            SDL_Color fg = (i == jobNum-1) ? kAccent : (i < jobNum-1 ? kTextMuted : kTextSecond);
            std::string prefix = (i < jobNum-1) ? "✓ " : (i == jobNum-1) ? "> " : "  ";
            drawText(r, m_fontSm, prefix + std::to_string(i+1) + ".  " + fname,
                     box.x + 24, listY, fg);
            listY += 16;
        }
    }

    // Error message
    if (!state.extractError.empty()) {
        drawText(r, m_fontSm, "Error: " + state.extractError,
                 box.x + 12, box.y + bh - 20, kDanger);
    }
}

// ─── Status toast ─────────────────────────────────────────────────────────────

void UI::drawStatusToast(SDL_Renderer* r, const AppState& state, int winW, int winH) {
    if (state.statusMsg.empty()) return;
    Uint32 now = SDL_GetTicks();
    if (state.statusExpiry > 0 && now > state.statusExpiry) return;

    int tw, th;
    TTF_SizeUTF8(m_fontMd, state.statusMsg.c_str(), &tw, &th);
    int pad = 14;
    int bw = tw + pad * 2, bh = th + pad;
    SDL_Rect box = { (winW - bw) / 2, winH - 80, bw, bh };

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_Color toastBg = { 30, 30, 40, 220 };
    drawRoundedRect(r, box, toastBg, kBorderLight, 6);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    drawText(r, m_fontMd, state.statusMsg, box.x + pad, box.y + pad/2, kTextPrimary);
}
