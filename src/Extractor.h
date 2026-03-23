// Copyright (c) 2026 Bob Amstadt
// SPDX-License-Identifier: MIT

#pragma once

#include <string>
#include <functional>

// Progress callback: (percent 0-100, current_time_seconds)
using ProgressCallback = std::function<void(float percent, double currentSec)>;

enum class EncodeMode {
    StreamCopy,       // Fast, keyframe-aligned, no re-encode
    SoftwareH264,     // libx264 + AAC (CPU)
    SoftwareHEVC,     // libx265 + AAC (CPU)
    VaapiH264,        // GPU H.264 — VAAPI for AMD/Intel, NVENC for NVIDIA
    VaapiHEVC,        // GPU H.265 — VAAPI for AMD/Intel, NVENC for NVIDIA
};

enum class GpuVendor { AMD, NVIDIA, Intel, Unknown };

struct GpuDevice {
    std::string path;              // /dev/dri/renderD128
    std::string label;             // display name, e.g. "AMD renderD128"
    GpuVendor   vendor       = GpuVendor::Unknown;
    int         cudaIndex    = 0;  // CUDA device index (NVIDIA only)
    bool        supportsEncode = true;  // false = decode/display only (no VCE/VCN/NVENC)
};

class Extractor {
public:
    // Returns empty string on success, error message on failure.
    // encodeQuality: QP value 10 (best) to 28 (fastest). Only used for re-encode modes.
    // lowPower: use LOW_POWER VAAPI entrypoint (AMD/Intel only).
    // gpu: selected GPU device; vendor determines whether VAAPI or NVENC is used.
    static std::string extract(
        const std::string& inputPath,
        const std::string& outputPath,
        double inPoint,
        double outPoint,
        EncodeMode mode,
        int encodeQuality = 18,
        bool lowPower = false,
        ProgressCallback progress = nullptr,
        const GpuDevice& gpu = {}
    );
};
