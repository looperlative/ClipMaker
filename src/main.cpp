// Copyright (c) 2026 Bob Amstadt
// SPDX-License-Identifier: MIT

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include <future>
#include <optional>
#include <chrono>
#include <fstream>
#include <sstream>
#include <dirent.h>
#include <unistd.h>
#include <iostream>

#include "VideoPlayer.h"
#include "Extractor.h"
#include "UI.h"
#include "Config.h"

// ─── File dialog via zenity/kdialog ──────────────────────────────────────────

static std::string openFileDialog(const std::string& startDir = "") {
    std::string dir = startDir.empty() ? "$HOME" : ("'" + startDir + "'");
    std::string zenCmd =
        "zenity --file-selection "
        "--title='Open Video' "
        "--filename=" + dir + "/ "
        "--file-filter='Video files (mp4 mov mkv avi webm flv m4v wmv ts) | *.mp4 *.mov *.mkv *.avi *.webm *.flv *.m4v *.wmv *.ts *.mts' "
        "--file-filter='All files | *' 2>/dev/null";
    std::string kdCmd =
        "kdialog --getopenfilename " + dir + " "
        "'Video files (*.mp4 *.mov *.mkv *.avi *.webm *.flv *.m4v *.wmv *.ts *.mts)' 2>/dev/null";
    FILE* f = popen((zenCmd + " || " + kdCmd).c_str(), "r");
    if (!f) return "";
    char buf[4096] = {};
    if (fgets(buf, sizeof(buf), f)) {
        std::string s(buf);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
            s.pop_back();
        pclose(f);
        return s;
    }
    pclose(f);
    return "";
}

static std::string dirOf(const std::string& path) {
    size_t slash = path.rfind('/');
    return (slash != std::string::npos) ? path.substr(0, slash) : path;
}

// Read the GPU model name for NVIDIA CUDA device index N from the
// /proc/driver/nvidia/gpus/<pci-addr>/information files.
// The entries are sorted by PCI address; their order usually matches CUDA
// device index order, which is good enough for a single-NVIDIA-GPU system.
static std::string nvidiaProcGpuModel(int cudaIdx) {
    DIR* d = opendir("/proc/driver/nvidia/gpus");
    if (!d) return "";

    // Collect all PCI-address directory names, sort them for stable ordering
    std::vector<std::string> entries;
    struct dirent* ent;
    while ((ent = readdir(d)) != nullptr) {
        if (ent->d_name[0] != '.') entries.push_back(ent->d_name);
    }
    closedir(d);
    std::sort(entries.begin(), entries.end());

    if (cudaIdx >= (int)entries.size()) return "";

    std::ifstream f("/proc/driver/nvidia/gpus/" + entries[cudaIdx] + "/information");
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("Model:", 0) == 0) {
            size_t pos = line.find_first_not_of(" \t", 6);
            return (pos != std::string::npos) ? line.substr(pos) : "";
        }
    }
    return "";
}

static std::vector<GpuDevice> detectGpuDevices() {
    std::vector<GpuDevice> devices;
    int nvidiaCount = 0;

    // ── Phase 1: DRM render nodes (/dev/dri/renderD*) ──────────────────────
    // Covers AMD, Intel, and NVIDIA when nvidia-drm.modeset=1 is set.
    for (int i = 128; i < 140; ++i) {
        std::string name = "renderD" + std::to_string(i);
        std::string path = "/dev/dri/" + name;
        if (access(path.c_str(), F_OK) != 0) continue;

        GpuDevice dev;
        dev.path = path;

        std::ifstream vf("/sys/class/drm/" + name + "/device/vendor");
        if (vf.is_open()) {
            std::string id;
            vf >> id;
            if      (id == "0x1002") dev.vendor = GpuVendor::AMD;
            else if (id == "0x10de") dev.vendor = GpuVendor::NVIDIA;
            else if (id == "0x8086") dev.vendor = GpuVendor::Intel;
        }

        switch (dev.vendor) {
            case GpuVendor::AMD:
            case GpuVendor::Intel: {
                dev.label = (dev.vendor == GpuVendor::AMD ? "AMD " : "Intel ") + name;
                // Check for VAAPI encode entrypoint via vainfo
                std::string vcmd = "vainfo --display drm --device " + path + " 2>&1";
                FILE* vf = popen(vcmd.c_str(), "r");
                dev.supportsEncode = false;
                if (vf) {
                    char vbuf[256];
                    while (fgets(vbuf, sizeof(vbuf), vf))
                        if (strstr(vbuf, "VAEntrypointEncSlice") ||
                            strstr(vbuf, "VAEntrypointEncSliceLP"))
                            dev.supportsEncode = true;
                    pclose(vf);
                }
                break;
            }
            case GpuVendor::NVIDIA: {
                dev.cudaIndex = nvidiaCount;
                std::string model = nvidiaProcGpuModel(nvidiaCount);
                dev.label = model.empty() ? "NVIDIA " + name : model;
                // Quick NVENC capability check (256x256 minimum for NVENC)
                std::string ncmd =
                    "ffmpeg -hide_banner -f lavfi -i color=black:s=256x256:r=25 "
                    "-frames:v 1 -vf format=yuv420p -c:v h264_nvenc -gpu " +
                    std::to_string(nvidiaCount) + " -f null - 2>&1";
                FILE* nf = popen(ncmd.c_str(), "r");
                dev.supportsEncode = false;
                if (nf) {
                    char nbuf[256];
                    while (fgets(nbuf, sizeof(nbuf), nf)) {
                        if (strstr(nbuf, "frame=") && strstr(nbuf, "fps="))
                            dev.supportsEncode = true;
                    }
                    // pclose exit code also works, but the frame= line is reliable
                    int rc = pclose(nf);
                    if (rc == 0) dev.supportsEncode = true;
                }
                nvidiaCount++;
                break;
            }
            default:
                dev.label = name;
                break;
        }
        devices.push_back(dev);
    }

    // ── Phase 2: /dev/nvidia* fallback ─────────────────────────────────────
    // When the NVIDIA proprietary driver runs without nvidia-drm.modeset=1 it
    // does NOT create DRM render nodes.  It does always create /dev/nvidia0,
    // /dev/nvidia1, … which we can use as stable identifiers.  For NVENC we
    // only need the CUDA device index, not a DRM path.
    if (nvidiaCount == 0) {
        for (int i = 0; i < 8; ++i) {
            std::string nvpath = "/dev/nvidia" + std::to_string(i);
            if (access(nvpath.c_str(), F_OK) != 0) break;

            GpuDevice dev;
            dev.path      = nvpath;
            dev.vendor    = GpuVendor::NVIDIA;
            dev.cudaIndex = i;

            std::string model = nvidiaProcGpuModel(i);
            dev.label = model.empty() ? "NVIDIA GPU " + std::to_string(i) : model;

            std::string ncmd =
                "ffmpeg -hide_banner -f lavfi -i color=black:s=256x256:r=25 "
                "-frames:v 1 -vf format=yuv420p -c:v h264_nvenc -gpu " +
                std::to_string(i) + " -f null - 2>&1";
            FILE* nf = popen(ncmd.c_str(), "r");
            dev.supportsEncode = false;
            if (nf) {
                char nbuf[256];
                while (fgets(nbuf, sizeof(nbuf), nf))
                    if (strstr(nbuf, "frame=") && strstr(nbuf, "fps="))
                        dev.supportsEncode = true;
                if (pclose(nf) == 0) dev.supportsEncode = true;
            }

            devices.push_back(dev);
        }
    }

    return devices;
}

static std::string saveFileDialog(const std::string& inputPath,
                                   OutputFormat fmt,
                                   const std::string& preferredOutputDir = "") {
    std::string base = inputPath;
    size_t slash = base.rfind('/');
    if (slash != std::string::npos) base = base.substr(slash + 1);
    size_t dot = base.rfind('.');
    std::string stem = (dot != std::string::npos) ? base.substr(0, dot) : base;
    // Use preferred output dir if set, otherwise same dir as input
    std::string outDir = preferredOutputDir.empty() ? dirOf(inputPath) : preferredOutputDir;
    std::string ext = std::string(".") + Config::extensionFor(fmt);
    std::string defaultName = outDir + "/" + stem + "_clip" + ext;

    std::string cmd =
        "zenity --file-selection --save --confirm-overwrite "
        "--title='Save Clip As' "
        "--filename='" + defaultName + "' 2>/dev/null || "
        "kdialog --getsavefilename '" + defaultName + "' 2>/dev/null";

    FILE* f = popen(cmd.c_str(), "r");
    if (!f) return "";
    char buf[4096] = {};
    if (fgets(buf, sizeof(buf), f)) {
        std::string s(buf);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
            s.pop_back();
        pclose(f);
        if (s.empty()) return "";
        // Ensure the path ends with the correct extension regardless of
        // what the user typed — avformat_alloc_output_context2 relies on it.
        std::string wantExt = std::string(".") + Config::extensionFor(fmt);
        std::string lower = s;
        for (char& c : lower) c = (char)tolower((unsigned char)c);
        if (lower.size() < wantExt.size() ||
            lower.substr(lower.size() - wantExt.size()) != wantExt) {
            s += wantExt;
        }
        return s;
    }
    pclose(f);
    return "";
}

// ─── GPU detection diagnostics (--detect-gpus) ───────────────────────────────

static void runGpuDetectionDiagnostics() {
    auto printFile = [](const std::string& path) -> std::string {
        std::ifstream f(path);
        if (!f.is_open()) return "(not found)";
        std::string s;
        std::getline(f, s);
        return s.empty() ? "(empty)" : s;
    };

    std::cout << "── DRM render nodes (/dev/dri/renderD*) ────────────────────────\n";
    int drmFound = 0;
    for (int i = 128; i < 140; ++i) {
        std::string name = "renderD" + std::to_string(i);
        std::string path = "/dev/dri/" + name;
        if (access(path.c_str(), F_OK) != 0) continue;
        ++drmFound;
        std::string vendorPath = "/sys/class/drm/" + name + "/device/vendor";
        std::string vendor = printFile(vendorPath);
        std::string devName = printFile("/sys/class/drm/" + name + "/device/uevent");
        std::cout << "  " << path << "\n";
        std::cout << "    vendor file : " << vendorPath << " = " << vendor << "\n";
        // Interpret vendor
        const char* vname = "unknown";
        if (vendor == "0x1002") vname = "AMD";
        else if (vendor == "0x10de") vname = "NVIDIA";
        else if (vendor == "0x8086") vname = "Intel";
        std::cout << "    vendor      : " << vname << "\n";
    }
    if (!drmFound) std::cout << "  (none)\n";

    std::cout << "\n── NVIDIA /dev/nvidia* nodes ────────────────────────────────────\n";
    int nvFound = 0;
    for (int i = 0; i < 8; ++i) {
        std::string p = "/dev/nvidia" + std::to_string(i);
        if (access(p.c_str(), F_OK) != 0) break;
        std::cout << "  " << p << "\n";
        ++nvFound;
    }
    std::cout << "  /dev/nvidiactl : "
              << (access("/dev/nvidiactl", F_OK) == 0 ? "present" : "absent") << "\n";
    if (!nvFound) std::cout << "  (no /dev/nvidia0 found)\n";

    std::cout << "\n── /proc/driver/nvidia/gpus ─────────────────────────────────────\n";
    DIR* d = opendir("/proc/driver/nvidia/gpus");
    if (!d) {
        std::cout << "  (not present — NVIDIA driver not loaded, or using nouveau)\n";
    } else {
        struct dirent* ent;
        std::vector<std::string> entries;
        while ((ent = readdir(d)) != nullptr)
            if (ent->d_name[0] != '.') entries.push_back(ent->d_name);
        closedir(d);
        std::sort(entries.begin(), entries.end());
        if (entries.empty()) {
            std::cout << "  (directory empty)\n";
        } else {
            for (int i = 0; i < (int)entries.size(); ++i) {
                std::cout << "  [" << i << "] " << entries[i] << "\n";
                std::string infoPath = "/proc/driver/nvidia/gpus/" + entries[i] + "/information";
                std::ifstream f(infoPath);
                std::string line;
                while (std::getline(f, line)) {
                    if (line.rfind("Model:", 0) == 0 ||
                        line.rfind("IRQ:",   0) == 0 ||
                        line.rfind("Bus Location:", 0) == 0)
                        std::cout << "      " << line << "\n";
                }
            }
        }
    }

    // Test each GPU's encoders with a real ffmpeg probe (1-frame null encode)
    auto testEncoder = [](const std::string& ffmpegArgs, const std::string& label) {
        std::string cmd = "ffmpeg -hide_banner -f lavfi -i color=black:s=256x256:r=25 "
                          "-frames:v 1 " + ffmpegArgs + " -f null - 2>&1";
        FILE* f = popen(cmd.c_str(), "r");
        if (!f) { std::cout << "    " << label << ": (failed to run ffmpeg)\n"; return; }
        std::string output, line;
        char buf[256];
        while (fgets(buf, sizeof(buf), f)) output += buf;
        int rc = pclose(f);
        if (rc == 0) {
            std::cout << "    " << label << ": OK\n";
        } else {
            // Extract the most relevant error line
            std::istringstream ss(output);
            std::string errLine;
            while (std::getline(ss, line)) {
                if (line.find("Error") != std::string::npos ||
                    line.find("error") != std::string::npos ||
                    line.find("Invalid") != std::string::npos ||
                    line.find("not support") != std::string::npos ||
                    line.find("Cannot") != std::string::npos)
                    errLine = line;
            }
            // Trim leading whitespace
            size_t p = errLine.find_first_not_of(" \t[]");
            std::cout << "    " << label << ": FAILED"
                      << (errLine.empty() ? "" : " — " + errLine.substr(p == std::string::npos ? 0 : p))
                      << "\n";
        }
    };

    std::cout << "\n── Encoder tests (ffmpeg 1-frame probe) ─────────────────────────\n";
    auto detectedDevs = detectGpuDevices();
    for (const auto& g : detectedDevs) {
        std::cout << "  " << g.label << ":\n";
        if (g.vendor == GpuVendor::NVIDIA) {
            // NVENC requires ≥ 256×256 input
            std::string gpuFlag = " -gpu " + std::to_string(g.cudaIndex);
            testEncoder("-vf format=yuv420p -c:v h264_nvenc" + gpuFlag, "h264_nvenc");
            testEncoder("-vf format=yuv420p -c:v hevc_nvenc" + gpuFlag, "hevc_nvenc");
        } else {
            std::string vaapiArgs = "-vaapi_device " + g.path +
                                    " -vf 'format=nv12,hwupload'";
            testEncoder(vaapiArgs + " -c:v h264_vaapi", "h264_vaapi");
            testEncoder(vaapiArgs + " -c:v hevc_vaapi", "hevc_vaapi");
        }
        std::cout << "    supportsEncode=" << (g.supportsEncode ? "yes" : "NO") << "\n";
    }

    std::cout << "\n── Final detected device list ───────────────────────────────────\n";
    auto devs = detectGpuDevices();
    if (devs.empty()) {
        std::cout << "  (none detected)\n";
    } else {
        for (const auto& g : devs) {
            const char* vname = "unknown";
            switch (g.vendor) {
                case GpuVendor::AMD:    vname = "AMD";    break;
                case GpuVendor::NVIDIA: vname = "NVIDIA"; break;
                case GpuVendor::Intel:  vname = "Intel";  break;
                default: break;
            }
            std::cout << "  label=\"" << g.label << "\""
                      << "  path=" << g.path
                      << "  vendor=" << vname
                      << "  cudaIndex=" << g.cudaIndex << "\n";
        }
    }
}

// ─── Main ─────────────────────────────────────────────────────────────────────

int main(int argc, char* argv[]) {
    if (argc > 1 && std::string(argv[1]) == "--detect-gpus") {
        runGpuDetectionDiagnostics();
        return 0;
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) < 0) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        return 1;
    }

    SDL_Window* window = SDL_CreateWindow(
        "ClipMaker",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        1280, 820,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN);
    if (!window) {
        std::cerr << "SDL_CreateWindow failed: " << SDL_GetError() << "\n";
        SDL_Quit();
        return 1;
    }
    SDL_SetWindowMinimumSize(window, 800, 560);

    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer) {
        std::cerr << "SDL_CreateRenderer failed: " << SDL_GetError() << "\n";
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    VideoPlayer player;
    UI          ui;
    AppState    state;
    Layout      layout;

    // Load saved config and apply to state
    Config cfg = Config::load();
    state.encodeMode    = cfg.encodeMode;
    state.outputFormat  = cfg.outputFormat;
    state.encodeQuality = cfg.encodeQuality;
    state.lowPower      = cfg.lowPower;

    // Detect available GPU render nodes and identify vendors
    state.gpuDevices = detectGpuDevices();
    std::cerr << "[ClipMaker] Detected GPUs:\n";
    for (const auto& d : state.gpuDevices)
        std::cerr << "  " << d.label << "  path=" << d.path
                  << "  cudaIndex=" << d.cudaIndex << "\n";
    if (state.gpuDevices.empty()) {
        std::cerr << "  (none found — adding renderD128 as fallback)\n";
        GpuDevice fallback;
        fallback.path  = "/dev/dri/renderD128";
        fallback.label = "renderD128";
        state.gpuDevices.push_back(fallback);
    }
    // Use saved device path if still present, otherwise first detected
    state.selectedGpu = state.gpuDevices[0];
    for (const auto& d : state.gpuDevices)
        if (d.path == cfg.gpuDevicePath) { state.selectedGpu = d; break; }
    std::cerr << "[ClipMaker] Selected GPU: " << state.selectedGpu.label << "\n";

    if (!ui.init(renderer)) {
        std::cerr << "UI init failed (no fonts found)\n";
    }

    // ── File-dialog state (runs off the main thread to keep SDL alive) ─────
    bool                     dialogPending      = false;
    bool                     openFileWasPlaying = false;
    std::future<std::string> openFileFuture;

    struct PendingSave {
        std::future<std::string> future;
        ExtractJob               job;
    };
    std::optional<PendingSave> pendingSave;

    // Extraction runs on a background thread
    std::thread         extractThread;
    std::atomic<bool>   extractDone       = false;
    std::atomic<bool>   extractWasPlaying = false;
    std::mutex          extractMutex;
    std::string         extractResult;

    // ── Callbacks ──────────────────────────────────────────────────────────

    UICallbacks cb;

    cb.onOpenFile = [&]() {
        if (dialogPending) return;
        openFileWasPlaying = player.isPlaying();
        if (openFileWasPlaying) player.pause();
        dialogPending  = true;
        openFileFuture = std::async(std::launch::async,
            [startDir = cfg.lastInputDir]() { return openFileDialog(startDir); });
    };

    cb.onTogglePlayPause = [&]() {
        if (!state.hasVideo) return;
        player.togglePlayPause();
    };

    cb.onSeek = [&](double t) {
        if (!state.hasVideo) return;
        player.seek(t);
    };

    cb.onSkip = [&](double delta) {
        if (!state.hasVideo) return;
        double t = std::max(0.0, std::min(state.duration, state.currentTime + delta));
        player.seek(t);
    };

    cb.onSetIn = [&]() {
        if (!state.hasVideo) return;
        state.inPoint = state.currentTime;
        if (state.outPoint >= 0 && state.inPoint >= state.outPoint) {
            state.outPoint = -1.0;
            state.statusMsg    = "Out point cleared (was before new In point)";
            state.statusExpiry = SDL_GetTicks() + 3000;
        }
    };

    cb.onSetOut = [&]() {
        if (!state.hasVideo) return;
        if (state.inPoint < 0) {
            state.statusMsg    = "Set an In point first";
            state.statusExpiry = SDL_GetTicks() + 3000;
            return;
        }
        if (state.currentTime <= state.inPoint) {
            state.statusMsg    = "Out point must be after In point";
            state.statusExpiry = SDL_GetTicks() + 3000;
            return;
        }
        state.outPoint = state.currentTime;
    };

    cb.onClearIn  = [&]() { state.inPoint  = -1.0; };
    cb.onClearOut = [&]() { state.outPoint = -1.0; };

    cb.onGoToIn  = [&]() { if (state.inPoint  >= 0) player.seek(state.inPoint);  };
    cb.onGoToOut = [&]() { if (state.outPoint >= 0) player.seek(state.outPoint); };

    cb.onSetInTime = [&](double t) {
        if (!state.hasVideo) return;
        if (t < 0) t = 0;
        if (t > state.duration) t = state.duration;
        if (state.outPoint >= 0 && t >= state.outPoint) t = state.outPoint - 1.0/30.0;
        state.inPoint = t;
    };
    cb.onSetOutTime = [&](double t) {
        if (!state.hasVideo) return;
        if (t > state.duration) t = state.duration;
        if (t < 0) t = 0;
        if (state.inPoint >= 0 && t <= state.inPoint) t = state.inPoint + 1.0/30.0;
        state.outPoint = t;
    };

    cb.onNudgeIn = [&](double delta) {
        if (!state.hasVideo || state.inPoint < 0) return;
        double t = state.inPoint + delta;
        if (t < 0) t = 0;
        if (state.outPoint >= 0 && t >= state.outPoint) t = state.outPoint - 1.0/30.0;
        state.inPoint = t;
    };
    cb.onNudgeOut = [&](double delta) {
        if (!state.hasVideo || state.outPoint < 0) return;
        double t = state.outPoint + delta;
        if (t > state.duration) t = state.duration;
        if (state.inPoint >= 0 && t <= state.inPoint) t = state.inPoint + 1.0/30.0;
        state.outPoint = t;
    };

    cb.onVolumeChange = [&](float v) {
        state.volume = v;
        player.setVolume(v);
    };

    cb.onEncodeModeChange = [&](EncodeMode mode) {
        state.encodeMode = mode;
        cfg.encodeMode   = mode;
        cfg.save();
    };

    cb.onOutputFormatChange = [&](OutputFormat fmt) {
        state.outputFormat = fmt;
        cfg.outputFormat   = fmt;
        cfg.save();
    };

    cb.onQualityChange = [&](int qp) {
        state.encodeQuality = qp;
        cfg.encodeQuality   = qp;
        cfg.save();
    };

    cb.onLowPowerChange = [&](bool lp) {
        state.lowPower = lp;
        cfg.lowPower   = lp;
        cfg.save();
    };

    cb.onGpuDeviceChange = [&](GpuDevice dev) {
        state.selectedGpu    = dev;
        cfg.gpuDevicePath    = dev.path;
        cfg.save();
    };

    // ── Queue add ────────────────────────────────────────────────────────────
    cb.onQueueAdd = [&]() {
        if (!state.hasVideo || state.inPoint < 0 || state.outPoint <= state.inPoint) {
            state.statusMsg    = "Set valid In and Out points first";
            state.statusExpiry = SDL_GetTicks() + 3000;
            return;
        }
        if (state.queueRunning || dialogPending) return;

        // Capture all job params now — state may change while the dialog is open
        ExtractJob job;
        job.inputPath  = player.filePath();
        job.inPoint    = state.inPoint;
        job.outPoint   = state.outPoint;
        job.encodeMode = state.encodeMode;
        job.quality    = state.encodeQuality;
        job.lowPower   = state.lowPower;
        job.gpu        = state.selectedGpu;

        dialogPending = true;
        pendingSave   = PendingSave{
            std::async(std::launch::async,
                [inputPath = job.inputPath, fmt = state.outputFormat, outDir = cfg.lastOutputDir]() {
                    return saveFileDialog(inputPath, fmt, outDir);
                }),
            job
        };
    };

    cb.onQueueRemove = [&](int idx) {
        if (idx >= 0 && idx < (int)state.extractQueue.size())
            state.extractQueue.erase(state.extractQueue.begin() + idx);
    };

    cb.onQueueJobGpuChange = [&](int idx, GpuDevice dev) {
        if (idx >= 0 && idx < (int)state.extractQueue.size())
            state.extractQueue[idx].gpu = dev;
    };

    // ── Run queue ────────────────────────────────────────────────────────────
    cb.onRunQueue = [&]() {
        if (state.extractQueue.empty() || state.queueRunning) return;

        bool wasPlaying = player.isPlaying();
        if (wasPlaying) player.pause();
        state.isPlaying = false;
        extractWasPlaying = wasPlaying;

        state.queueRunning    = true;
        state.queueIndex      = 0;
        state.extracting      = true;
        state.extractProgress = 0.0f;
        state.extractCurrentSec = 0.0;
        state.extractError    = "";
        state.lastOutputPath  = "";

        if (extractThread.joinable()) extractThread.join();

        extractThread = std::thread([&]() {
            while (true) {
                int idx;
                ExtractJob job;
                {
                    std::lock_guard<std::mutex> lk(extractMutex);
                    if (state.queueIndex >= (int)state.extractQueue.size()) break;
                    idx = state.queueIndex;
                    job = state.extractQueue[idx];
                }

                {
                    std::lock_guard<std::mutex> lk(extractMutex);
                    state.extractProgress   = 0.f;
                    state.extractCurrentSec = 0.0;
                }

                auto t0 = std::chrono::steady_clock::now();
                std::string err = Extractor::extract(
                    job.inputPath, job.outputPath,
                    job.inPoint, job.outPoint,
                    job.encodeMode, job.quality, job.lowPower,
                    [&](float pct, double sec) {
                        std::lock_guard<std::mutex> lk(extractMutex);
                        state.extractProgress   = pct;
                        state.extractCurrentSec = sec;
                    },
                    job.gpu);
                double elapsed = std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - t0).count();

                {
                    std::lock_guard<std::mutex> lk(extractMutex);
                    if (!err.empty()) {
                        extractResult = "Job " + std::to_string(idx+1) + " failed: " + err;
                        break;
                    }
                    state.lastOutputPath        = job.outputPath;
                    state.lastExtractElapsedSec = elapsed;
                    cfg.lastOutputDir           = dirOf(job.outputPath);
                    state.queueIndex++;
                }
            }
            cfg.save();
            extractDone = true;
        });
    };

    cb.onExtract = [&]() {};  // kept for compat, not used

    // ── Open file from command line ─────────────────────────────────────────
    if (argc > 1) {
        std::string path = argv[1];
        if (player.open(path)) {
            state.hasVideo    = true;
            state.duration    = player.duration();
            state.videoW      = player.displayWidth();
            state.videoH      = player.displayHeight();
            state.fps         = player.fps();
            SDL_SetWindowTitle(window, ("ClipMaker — " + path.substr(path.rfind('/')+1)).c_str());
            player.play();
        }
    }

    // ── Main loop ───────────────────────────────────────────────────────────
    bool running = true;
    while (running) {

        // Check extraction completion
        if (extractDone.exchange(false)) {
            std::string result;
            { std::lock_guard<std::mutex> lk(extractMutex); result = extractResult; }
            state.extracting  = false;
            state.queueRunning = false;
            state.extractQueue.clear();
            state.queueIndex  = 0;
            if (extractWasPlaying.exchange(false)) {
                player.play();
                state.isPlaying = true;
            }
            if (result.empty()) {
                double e = state.lastExtractElapsedSec;
                char timebuf[32];
                if (e >= 60.0)
                    std::snprintf(timebuf, sizeof(timebuf), " (%dm %ds)",
                                  (int)(e / 60), (int)e % 60);
                else
                    std::snprintf(timebuf, sizeof(timebuf), " (%.1fs)", e);
                state.statusMsg    = "All done" + std::string(timebuf) + ": " + state.lastOutputPath;
                state.statusExpiry = SDL_GetTicks() + 5000;
            } else {
                state.extractError = result;
                state.statusMsg    = "Extraction failed: " + result;
                state.statusExpiry = SDL_GetTicks() + 6000;
            }
        }

        // Check open-file dialog result
        if (openFileFuture.valid() &&
            openFileFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            std::string path = openFileFuture.get();
            dialogPending = false;
            if (path.empty()) {
                if (openFileWasPlaying) player.play();
            } else {
                player.close();
                // Preserve fields that survive across file opens
                auto gpuDevices  = state.gpuDevices;
                auto selectedGpu = state.selectedGpu;
                state = AppState{};
                state.gpuDevices  = gpuDevices;
                state.selectedGpu = selectedGpu;
                if (!player.open(path)) {
                    state.statusMsg    = "Failed to open: " + path;
                    state.statusExpiry = SDL_GetTicks() + 4000;
                } else {
                    state.hasVideo    = true;
                    state.duration    = player.duration();
                    state.videoW      = player.videoWidth();
                    state.videoH      = player.videoHeight();
                    state.fps         = player.fps();
                    state.currentTime = 0.0;
                    state.encodeMode   = cfg.encodeMode;
                    state.outputFormat = cfg.outputFormat;
                    state.encodeQuality = cfg.encodeQuality;
                    state.lowPower      = cfg.lowPower;
                    cfg.lastInputDir   = dirOf(path);
                    cfg.save();
                    SDL_SetWindowTitle(window,
                        ("ClipMaker — " + path.substr(path.rfind('/')+1)).c_str());
                    player.play();
                }
            }
        }

        // Check save-file (queue add) dialog result
        if (pendingSave &&
            pendingSave->future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            std::string outPath = pendingSave->future.get();
            ExtractJob  job     = pendingSave->job;
            pendingSave.reset();
            dialogPending = false;
            if (!outPath.empty()) {
                job.outputPath = outPath;
                state.extractQueue.push_back(job);
                state.statusMsg    = "Added to queue (" +
                    std::to_string(state.extractQueue.size()) + " jobs)";
                state.statusExpiry = SDL_GetTicks() + 2000;
            }
        }

        // Poll events
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) { running = false; break; }

            if (e.type == SDL_KEYDOWN && !state.extracting) {
                SDL_Keycode key = e.key.keysym.sym;
                bool shift = (e.key.keysym.mod & KMOD_SHIFT) != 0;
                bool ctrl  = (e.key.keysym.mod & KMOD_CTRL)  != 0;

                switch (key) {
                    case SDLK_SPACE:      cb.onTogglePlayPause(); break;
                    case SDLK_i:          cb.onSetIn();           break;
                    case SDLK_o:
                        if (ctrl) cb.onOpenFile();
                        else      cb.onSetOut();
                        break;
                    case SDLK_LEFT:       cb.onSkip(shift ? -1.0 : -5.0); break;
                    case SDLK_RIGHT:      cb.onSkip(shift ?  1.0 :  5.0); break;
                    case SDLK_HOME:       cb.onSeek(0.0);         break;
                    case SDLK_END:        cb.onSeek(state.duration); break;
                    case SDLK_COMMA: {    // , / < — nudge in or out point back
                        double step = shift ? 1.0 : 1.0/30.0;
                        bool alt = (e.key.keysym.mod & KMOD_ALT) != 0;
                        if (alt) cb.onNudgeIn(-step);
                        else     cb.onNudgeOut(-step);
                        break;
                    }
                    case SDLK_PERIOD: {   // . / > — nudge in or out point forward
                        double step = shift ? 1.0 : 1.0/30.0;
                        bool alt = (e.key.keysym.mod & KMOD_ALT) != 0;
                        if (alt) cb.onNudgeIn(step);
                        else     cb.onNudgeOut(step);
                        break;
                    }
                    case SDLK_e:
                        if (ctrl) cb.onExtract();
                        break;
                    default: break;
                }
            }

            // Window resize
            if (e.type == SDL_WINDOWEVENT &&
                e.window.event == SDL_WINDOWEVENT_RESIZED) {
                // layout recomputed each frame
            }

            if (!state.extracting) {
                int winW, winH;
                SDL_GetWindowSize(window, &winW, &winH);
                layout.compute(winW, winH, (int)state.extractQueue.size(), state.encodeMode);
                ui.handleEvent(e, state, cb, layout);
            }
        }

        // Update player state
        if (player.isOpen()) {
            state.currentTime = player.currentTime();
            state.isPlaying   = player.isPlaying();
        }

        // Compute layout
        int winW, winH;
        SDL_GetWindowSize(window, &winW, &winH);
        layout.compute(winW, winH, (int)state.extractQueue.size(), state.encodeMode);

        // ── Render ──────────────────────────────────────────────────────────
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);

        // Video frame
        if (player.isOpen()) {
            player.update(renderer, layout.videoRect);
        } else {
            // Drop zone background
            SDL_SetRenderDrawColor(renderer, 18, 18, 18, 255);
            SDL_RenderFillRect(renderer, &layout.videoRect);
            // Centered hint text
            ui.draw(renderer, state, layout);
            // Draw "drop a file" hint in video area
            int cx = layout.videoRect.x + layout.videoRect.w / 2;
            int cy = layout.videoRect.y + layout.videoRect.h / 2;
            // (font drawing via UI internals — just show status)
            SDL_RenderPresent(renderer);
            SDL_Delay(16);
            continue;
        }

        // UI overlay
        ui.draw(renderer, state, layout);

        // Queue panel
        if (!state.extractQueue.empty()) {
            ui.drawQueuePanel(renderer, state, layout);
        }

        // Progress overlay
        if (state.extracting) {
            ui.drawProgressOverlay(renderer, state, winW, winH);
        }

        SDL_RenderPresent(renderer);
    }

    // ── Cleanup ─────────────────────────────────────────────────────────────
    player.close();
    if (extractThread.joinable()) extractThread.join();
    ui.shutdown();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
