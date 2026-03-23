// Copyright (c) 2026 Bob Amstadt
// SPDX-License-Identifier: MIT

#pragma once

#include <string>
#include "Extractor.h"

enum class OutputFormat {
    MP4,
    MKV,
    MOV,
};

struct Config {
    EncodeMode   encodeMode    = EncodeMode::StreamCopy;
    OutputFormat outputFormat  = OutputFormat::MP4;
    int          encodeQuality = 18;   // QP: 18 (best) .. 28 (fastest)
    bool         lowPower      = false; // VAAPI LOW_POWER entrypoint
    std::string  gpuDevicePath = "/dev/dri/renderD128"; // selected GPU render node
    std::string  lastInputDir;
    std::string  lastOutputDir;

    // Returns the file extension string (no dot)
    static const char* extensionFor(OutputFormat fmt);

    // Returns the display label
    static const char* labelFor(OutputFormat fmt);

    // Serialize/deserialize EncodeMode
    static const char*  encodeModeToStr(EncodeMode m);
    static EncodeMode   strToEncodeMode(const std::string& s);

    // Serialize/deserialize OutputFormat
    static const char*  outputFormatToStr(OutputFormat f);
    static OutputFormat strToOutputFormat(const std::string& s);

    // Load from ~/.config/clipmaker/config.ini (creates defaults if missing)
    static Config load();

    // Save to ~/.config/clipmaker/config.ini
    void save() const;

private:
    static std::string configPath();
};
