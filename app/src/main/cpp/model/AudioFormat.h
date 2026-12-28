#pragma once

extern "C" {
#include "FFmpeg/libavutil/channel_layout.h"
#include "FFmpeg/libavutil/samplefmt.h"
}

struct AudioFormat {
    int sampleRate = -1;
    AVSampleFormat sampleFormat = AV_SAMPLE_FMT_NONE;
    /// 由创建者持有。接收者需要保存时用 av_channel_layout_copy 拷贝。
    AVChannelLayout channelLayout = {};
};
