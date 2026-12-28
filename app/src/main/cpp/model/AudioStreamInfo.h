#pragma once

#include <string>
#include "defines/CodecType.h"
#include "model/ChannelLayout.h"

struct AudioStreamInfo {
    int streamIndex = -1;
    int sampleRate = -1;
    ChannelLayout channelLayout;
    std::string language;
    std::string title;
    std::string codecName;
    CodecType codecType = CodecType::UNKNOWN;
};
