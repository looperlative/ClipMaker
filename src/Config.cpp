// Copyright (c) 2026 Bob Amstadt
// SPDX-License-Identifier: MIT

#include "Config.h"
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <cstdlib>

// ─── String converters ────────────────────────────────────────────────────────

const char* Config::extensionFor(OutputFormat fmt) {
    switch (fmt) {
        case OutputFormat::MKV: return "mkv";
        case OutputFormat::MOV: return "mov";
        default:                return "mp4";
    }
}

const char* Config::labelFor(OutputFormat fmt) {
    switch (fmt) {
        case OutputFormat::MKV: return "MKV";
        case OutputFormat::MOV: return "MOV";
        default:                return "MP4";
    }
}

const char* Config::encodeModeToStr(EncodeMode m) {
    switch (m) {
        case EncodeMode::SoftwareH264: return "sw_h264";
        case EncodeMode::SoftwareHEVC: return "sw_h265";
        case EncodeMode::VaapiH264:    return "gpu_h264";
        case EncodeMode::VaapiHEVC:    return "gpu_h265";
        default:                       return "stream_copy";
    }
}

EncodeMode Config::strToEncodeMode(const std::string& s) {
    if (s == "sw_h264")    return EncodeMode::SoftwareH264;
    if (s == "sw_h265")    return EncodeMode::SoftwareHEVC;
    if (s == "gpu_h264")   return EncodeMode::VaapiH264;
    if (s == "gpu_h265")   return EncodeMode::VaapiHEVC;
    return EncodeMode::StreamCopy;
}

const char* Config::outputFormatToStr(OutputFormat f) {
    switch (f) {
        case OutputFormat::MKV: return "mkv";
        case OutputFormat::MOV: return "mov";
        default:                return "mp4";
    }
}

OutputFormat Config::strToOutputFormat(const std::string& s) {
    if (s == "mkv") return OutputFormat::MKV;
    if (s == "mov") return OutputFormat::MOV;
    return OutputFormat::MP4;
}

// ─── Path helpers ─────────────────────────────────────────────────────────────

std::string Config::configPath() {
    const char* home = getenv("HOME");
    if (!home) home = "/tmp";
    std::string dir = std::string(home) + "/.config/clipmaker";
    // Ensure directory exists
    mkdir(dir.c_str(), 0755);
    return dir + "/config.ini";
}

// ─── Load ─────────────────────────────────────────────────────────────────────

Config Config::load() {
    Config cfg;
    std::ifstream f(configPath());
    if (!f.is_open()) return cfg;  // return defaults

    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#' || line[0] == '[') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        // Trim whitespace
        auto trim = [](std::string& s) {
            size_t a = s.find_first_not_of(" \t\r\n");
            size_t b = s.find_last_not_of(" \t\r\n");
            s = (a == std::string::npos) ? "" : s.substr(a, b - a + 1);
        };
        trim(key); trim(val);

        if (key == "encode_mode")    cfg.encodeMode    = strToEncodeMode(val);
        if (key == "output_format")  cfg.outputFormat  = strToOutputFormat(val);
        if (key == "encode_quality") cfg.encodeQuality = std::stoi(val.empty() ? "18" : val);
        if (key == "low_power")      cfg.lowPower      = (val == "1" || val == "true");
        if (key == "vaapi_device")   cfg.gpuDevicePath = val;
        if (key == "last_input_dir")  cfg.lastInputDir  = val;
        if (key == "last_output_dir") cfg.lastOutputDir = val;
    }
    return cfg;
}

// ─── Save ─────────────────────────────────────────────────────────────────────

void Config::save() const {
    std::ofstream f(configPath());
    if (!f.is_open()) return;
    f << "# ClipMaker configuration\n";
    f << "encode_mode="    << encodeModeToStr(encodeMode)    << "\n";
    f << "output_format="  << outputFormatToStr(outputFormat) << "\n";
    f << "encode_quality=" << encodeQuality                   << "\n";
    f << "low_power="      << (lowPower ? "1" : "0")          << "\n";
    f << "vaapi_device="   << gpuDevicePath                   << "\n";
    f << "last_input_dir=" << lastInputDir                    << "\n";
    f << "last_output_dir=" << lastOutputDir                  << "\n";
}
