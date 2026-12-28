#pragma once

#include <cstdint>
#include <string>

struct ChannelLayout {
    /// AVChannelOrder（NATIVE / CUSTOM / AMBISONIC / UNSPEC ...）
    int order = 0;
    int nbChannels = 0;
    /// order == AV_CHANNEL_ORDER_NATIVE 时有效，对应 AV_CH_LAYOUT_*
    uint64_t mask = 0;
    /// 来自 av_channel_layout_describe，例如 "stereo"、"5.1"
    std::string description;
};
