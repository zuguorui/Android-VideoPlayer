#pragma once

extern "C" {
#include "FFmpeg/libavutil/rational.h"
}

/// 当前正在解码的轨道。只在工作线程全部停止时修改。
struct StreamState {
    int streamIndex = -1;
    AVRational timeBase = {1, 1};
    // for video
    float fps = 0.0f;
    // for audio
    int sampleRate = 0;
};
