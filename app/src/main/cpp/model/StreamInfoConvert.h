#pragma once

#include "model/AudioStreamInfo.h"
#include "model/ChannelLayout.h"
#include "model/StreamInfo.h"
#include "model/SubtitleStreamInfo.h"
#include "model/VideoStreamInfo.h"

extern "C" {
#include "FFmpeg/libavutil/channel_layout.h"
}

inline ChannelLayout channelLayoutFromAV(const AVChannelLayout &layout) {
    ChannelLayout out;
    out.order = static_cast<int>(layout.order);
    out.nbChannels = layout.nb_channels;
    if (layout.order == AV_CHANNEL_ORDER_NATIVE) {
        out.mask = layout.u.mask;
    }
    char buf[256] = {};
    if (av_channel_layout_describe(&layout, buf, sizeof(buf)) >= 0) {
        out.description = buf;
    }
    return out;
}

inline AudioStreamInfo toAudioStreamInfo(const StreamInfo &info) {
    AudioStreamInfo out;
    out.streamIndex = info.streamIndex;
    out.sampleRate = info.sampleRate;
    out.channelLayout = channelLayoutFromAV(info.channelLayout);
    out.language = info.language;
    out.title = info.title;
    out.codecName = info.codecName;
    out.codecType = info.codecType;
    return out;
}

inline SubtitleStreamInfo toSubtitleStreamInfo(const StreamInfo &info) {
    SubtitleStreamInfo out;
    out.streamIndex = info.streamIndex;
    out.language = info.language;
    out.title = info.title;
    out.codecName = info.codecName;
    return out;
}

inline VideoStreamInfo toVideoStreamInfo(const StreamInfo &info) {
    VideoStreamInfo out;
    out.streamIndex = info.streamIndex;
    out.width = info.width;
    out.height = info.height;
    out.fps = info.fps;
    out.rotate = info.rotate;
    out.language = info.language;
    out.title = info.title;
    out.codecName = info.codecName;
    out.codecType = info.codecType;
    return out;
}
