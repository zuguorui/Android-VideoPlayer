#pragma once

#include <cstdint>
#include <string>
#include "defines/CodecType.h"

struct VideoStreamInfo {
    int streamIndex = -1;
    int32_t width = -1;
    int32_t height = -1;
    float fps = -1;
    int rotate = 0;
    std::string language;
    std::string title;
    std::string codecName;
    CodecType codecType = CodecType::UNKNOWN;
};
