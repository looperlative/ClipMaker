// Copyright (c) 2026 Bob Amstadt
// SPDX-License-Identifier: MIT

#include "Extractor.h"
#include <cstring>
#include <iostream>
#include <sstream>
#include <iomanip>
#include <deque>
#include <cstdio>
#include <thread>
#include <atomic>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/mathematics.h>
}

static std::string avErr(int ret) {
    char buf[256];
    av_strerror(ret, buf, sizeof(buf));
    return std::string(buf);
}

#define LOG_ERR(msg) std::cerr << "[Extractor] " << msg << "\n"

// Map file extension -> FFmpeg format name so avformat_alloc_output_context2
// never has to guess. Falls back to nullptr (auto-detect) for unknown extensions.
static const char* fmtNameFromPath(const std::string& path) {
    size_t dot = path.rfind('.');
    if (dot == std::string::npos) return nullptr;
    std::string ext = path.substr(dot + 1);
    for (char& c : ext) c = (char)tolower((unsigned char)c);
    if (ext == "mp4" || ext == "m4v") return "mp4";
    if (ext == "mkv")                 return "matroska";
    if (ext == "mov")                 return "mov";
    if (ext == "avi")                 return "avi";
    if (ext == "ts"  || ext == "mts") return "mpegts";
    if (ext == "webm")                return "webm";
    return nullptr;
}

// ─── Stream-copy extraction ───────────────────────────────────────────────────

static std::string extractStreamCopy(
    const std::string& inputPath,
    const std::string& outputPath,
    double inPoint,
    double outPoint,
    ProgressCallback progress)
{
    AVFormatContext* inFmt  = nullptr;
    AVFormatContext* outFmt = nullptr;
    int ret = 0;

    LOG_ERR("stream-copy: input=" << inputPath << " output=" << outputPath
            << " in=" << inPoint << " out=" << outPoint);

    if ((ret = avformat_open_input(&inFmt, inputPath.c_str(), nullptr, nullptr)) < 0) {
        LOG_ERR("Cannot open input: " << avErr(ret));
        return "Cannot open input: " + avErr(ret);
    }
    if ((ret = avformat_find_stream_info(inFmt, nullptr)) < 0) {
        avformat_close_input(&inFmt);
        LOG_ERR("Cannot read stream info: " << avErr(ret));
        return "Cannot read stream info: " + avErr(ret);
    }

    const char* fmtName = fmtNameFromPath(outputPath);
    LOG_ERR("stream-copy: format=" << (fmtName ? fmtName : "(auto)"));
    if ((ret = avformat_alloc_output_context2(&outFmt, nullptr, fmtName, outputPath.c_str())) < 0) {
        avformat_close_input(&inFmt);
        LOG_ERR("Cannot create output context: " << avErr(ret));
        return "Cannot create output context: " + avErr(ret);
    }

    // Map all streams
    std::vector<int> streamMap(inFmt->nb_streams, -1);
    int outStreamIdx = 0;
    for (unsigned i = 0; i < inFmt->nb_streams; ++i) {
        AVStream* inStream  = inFmt->streams[i];
        AVMediaType type = inStream->codecpar->codec_type;
        if (type != AVMEDIA_TYPE_VIDEO && type != AVMEDIA_TYPE_AUDIO)
            continue;
        AVStream* outStream = avformat_new_stream(outFmt, nullptr);
        if (!outStream) continue;
        avcodec_parameters_copy(outStream->codecpar, inStream->codecpar);

        // Resolve the correct codec_tag for the output container.
        // Zeroing it lets avformat_write_header pick one, but some containers
        // (e.g. MP4) require a specific tag and reject codec_tag=0.
        // av_codec_get_tag2 returns the right tag or 0 if unsupported.
        unsigned int tag = 0;
        if (av_codec_get_tag2(outFmt->oformat->codec_tag,
                              inStream->codecpar->codec_id, &tag) == 0) {
            // Codec not natively supported by this container — zero it and
            // let the muxer decide (it may still work, e.g. HEVC in MP4).
            tag = 0;
        }
        outStream->codecpar->codec_tag = tag;
        outStream->time_base = inStream->time_base;

        LOG_ERR("stream " << i << ": codec_id=" << inStream->codecpar->codec_id
                << " type=" << type << " tag=" << tag);
        streamMap[i] = outStreamIdx++;
    }

    if (outStreamIdx == 0) {
        avformat_close_input(&inFmt);
        avformat_free_context(outFmt);
        return "No compatible streams found for output container";
    }

    if (!(outFmt->oformat->flags & AVFMT_NOFILE)) {
        if ((ret = avio_open(&outFmt->pb, outputPath.c_str(), AVIO_FLAG_WRITE)) < 0) {
            avformat_close_input(&inFmt);
            avformat_free_context(outFmt);
            LOG_ERR("Cannot open output file: " << avErr(ret));
            return "Cannot open output file: " + avErr(ret);
        }
    }

    if ((ret = avformat_write_header(outFmt, nullptr)) < 0) {
        if (!(outFmt->oformat->flags & AVFMT_NOFILE)) avio_closep(&outFmt->pb);
        avformat_close_input(&inFmt);
        avformat_free_context(outFmt);
        LOG_ERR("Cannot write header: " << avErr(ret));
        return "Cannot write header: " + avErr(ret);
    }

    // Seek to just before inPoint
    int64_t seekTs = (int64_t)(inPoint * AV_TIME_BASE);
    av_seek_frame(inFmt, -1, seekTs, AVSEEK_FLAG_BACKWARD);

    double clipDuration = outPoint - inPoint;
    AVPacket* pkt = av_packet_alloc();
    int pktCount = 0;

    while (av_read_frame(inFmt, pkt) >= 0) {
        int si = pkt->stream_index;
        if (si >= (int)inFmt->nb_streams || streamMap[si] < 0) {
            av_packet_unref(pkt);
            continue;
        }

        AVStream* inStream  = inFmt->streams[si];
        AVStream* outStream = outFmt->streams[streamMap[si]];

        double pktTime = (pkt->pts != AV_NOPTS_VALUE)
            ? av_q2d(inStream->time_base) * pkt->pts
            : av_q2d(inStream->time_base) * pkt->dts;

        if (pktTime < inPoint) { av_packet_unref(pkt); continue; }
        if (pktTime > outPoint) { av_packet_unref(pkt); break; }

        // Remap timestamps
        pkt->stream_index = streamMap[si];
        int64_t offsetTs  = (int64_t)(inPoint / av_q2d(inStream->time_base));
        if (pkt->pts != AV_NOPTS_VALUE) pkt->pts -= offsetTs;
        if (pkt->dts != AV_NOPTS_VALUE) pkt->dts -= offsetTs;
        pkt->pts = av_rescale_q_rnd(pkt->pts, inStream->time_base, outStream->time_base,
                                    (AVRounding)(AV_ROUND_NEAR_INF | AV_ROUND_PASS_MINMAX));
        pkt->dts = av_rescale_q_rnd(pkt->dts, inStream->time_base, outStream->time_base,
                                    (AVRounding)(AV_ROUND_NEAR_INF | AV_ROUND_PASS_MINMAX));
        pkt->duration = av_rescale_q(pkt->duration, inStream->time_base, outStream->time_base);
        pkt->pos = -1;

        // av_interleaved_write_frame takes ownership of the packet data;
        // do NOT call av_packet_unref afterwards.
        ret = av_interleaved_write_frame(outFmt, pkt);
        if (ret < 0)
            LOG_ERR("av_interleaved_write_frame error: " << avErr(ret));
        ++pktCount;

        if (progress && clipDuration > 0) {
            double elapsed = pktTime - inPoint;
            progress((float)(elapsed / clipDuration * 100.0), pktTime);
        }
    }

    LOG_ERR("stream-copy wrote " << pktCount << " packets");
    av_packet_free(&pkt);
    av_write_trailer(outFmt);

    if (!(outFmt->oformat->flags & AVFMT_NOFILE))
        avio_closep(&outFmt->pb);

    avformat_close_input(&inFmt);
    avformat_free_context(outFmt);

    if (progress) progress(100.0f, outPoint);
    return "";
}

// ─── Re-encode via ffmpeg subprocess ─────────────────────────────────────────

// Shell-escape a single argument (wrap in single quotes, escape internal ones)
static std::string shellQuote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else           out += c;
    }
    out += "'";
    return out;
}

static std::string extractReEncode(
    const std::string& inputPath,
    const std::string& outputPath,
    double inPoint,
    double outPoint,
    EncodeMode mode,
    int encodeQuality,
    bool lowPower,
    ProgressCallback progress,
    const GpuDevice& gpu)
{
    const bool useGpuMode = (mode == EncodeMode::VaapiH264 || mode == EncodeMode::VaapiHEVC);
    const bool useHevc    = (mode == EncodeMode::VaapiHEVC  || mode == EncodeMode::SoftwareHEVC);
    const bool useNvenc   = useGpuMode && (gpu.vendor == GpuVendor::NVIDIA);
    const bool useVaapi   = useGpuMode && !useNvenc;

    double clipDuration = outPoint - inPoint;
    if (clipDuration <= 0) return "Invalid in/out points";

    // Format seconds as HH:MM:SS.mmm for ffmpeg -ss / -t
    auto fmtTime = [](double t) -> std::string {
        int h = (int)(t / 3600);
        int m = (int)(t / 60) % 60;
        double s = t - h*3600 - m*60;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%02d:%02d:%06.3f", h, m, s);
        return buf;
    };

    std::string cmd = "ffmpeg -hide_banner -y";
    cmd += " -ss " + fmtTime(inPoint);
    cmd += " -i "  + shellQuote(inputPath);
    cmd += " -t "  + fmtTime(clipDuration);

    if (useVaapi) {
        std::string dev = gpu.path.empty() ? "/dev/dri/renderD128" : gpu.path;
        cmd += " -vaapi_device " + shellQuote(dev);
        cmd += " -vf 'format=nv12,hwupload'";
        cmd += std::string(" -c:v ") + (useHevc ? "hevc_vaapi" : "h264_vaapi");
        cmd += " -qp " + std::to_string(encodeQuality);
        if (lowPower) cmd += " -low_power 1";
    } else if (useNvenc) {
        cmd += std::string(" -c:v ") + (useHevc ? "hevc_nvenc" : "h264_nvenc");
        cmd += " -gpu " + std::to_string(gpu.cudaIndex);
        cmd += " -rc constqp -qp " + std::to_string(encodeQuality);
        cmd += " -preset p4";
    } else {
        cmd += std::string(" -c:v ") + (useHevc ? "libx265" : "libx264");
        cmd += " -preset fast";
        cmd += " -crf " + std::to_string(encodeQuality);
    }

    cmd += " -c:a aac -b:a 192k -ac 2";
    cmd += " -stats_period 0.5";
    cmd += " " + shellQuote(outputPath);
    cmd += " 2>&1 </dev/null";

    LOG_ERR("Running: " << cmd);

    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return "Failed to launch ffmpeg";

    char line[512];
    std::deque<std::string> lastLines;  // rolling window of last 6 non-empty lines
    while (fgets(line, sizeof(line), pipe)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();

        if (progress) {
            auto pos = s.find("time=");
            if (pos != std::string::npos) {
                int h = 0, m = 0; float sec = 0.f;
                if (std::sscanf(s.c_str() + pos + 5, "%d:%d:%f", &h, &m, &sec) == 3) {
                    double elapsed = h*3600.0 + m*60.0 + sec;
                    float pct = (float)(elapsed / clipDuration * 100.0);
                    if (pct > 100.f) pct = 100.f;
                    progress(pct, inPoint + elapsed);
                }
            }
        }
        if (!s.empty()) {
            lastLines.push_back(s);
            if (lastLines.size() > 6) lastLines.pop_front();
        }
    }

    int exitCode = pclose(pipe);
    if (exitCode != 0) {
        // Join the last few lines so the UI shows the actual ffmpeg error
        std::string errMsg;
        for (const auto& l : lastLines) {
            if (!errMsg.empty()) errMsg += " | ";
            errMsg += l;
        }
        return "ffmpeg failed: " + errMsg;
    }

    if (progress) progress(100.f, outPoint);
    return "";
}

// ─── Public API ───────────────────────────────────────────────────────────────

std::string Extractor::extract(
    const std::string& inputPath,
    const std::string& outputPath,
    double inPoint,
    double outPoint,
    EncodeMode mode,
    int encodeQuality,
    bool lowPower,
    ProgressCallback progress,
    const GpuDevice& gpu)
{
    if (mode == EncodeMode::StreamCopy)
        return extractStreamCopy(inputPath, outputPath, inPoint, outPoint, progress);
    else
        return extractReEncode(inputPath, outputPath, inPoint, outPoint, mode,
                               encodeQuality, lowPower, progress, gpu);
}
