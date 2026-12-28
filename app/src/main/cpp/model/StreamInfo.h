//
// Created by 祖国瑞 on 2022/9/24.
//

#pragma once

#include <cstdint>
#include <string>
#include "defines/CodecType.h"

extern "C" {
#include "FFmpeg/libavcodec/avcodec.h"
}

struct StreamInfo {

    int streamIndex = -1;
    AVMediaType type = AVMEDIA_TYPE_UNKNOWN;
    CodecType codecType = CodecType::UNKNOWN;
    AVRational timeBase = {1, 1};

    std::string language;
    std::string title;
    std::string codecName;
    int disposition = 0;

    // audio
    int32_t sampleRate = -1;
    AVSampleFormat sampleFormat = AV_SAMPLE_FMT_NONE;
    /// 由 FFmpegDecoder 负责 uninit
    AVChannelLayout channelLayout = {};

    // video
    int32_t width = -1;
    int32_t height = -1;
    float fps = -1;
    AVPixelFormat pixelFormat = AV_PIX_FMT_NONE;
    int rotate = 0;
    AVColorSpace colorSpace = AVCOL_SPC_UNSPECIFIED;
    AVColorRange colorRange = AVCOL_RANGE_UNSPECIFIED;
    AVColorTransferCharacteristic colorTrc = AVCOL_TRC_UNSPECIFIED;
    AVColorPrimaries colorPrimaries = AVCOL_PRI_UNSPECIFIED;

    // HDR 静态元数据，单位nit，0表示没有
    float masteringMaxLuminance = 0;
    float masteringMinLuminance = 0;
    float maxCLL = 0;
    float maxFALL = 0;
};
