#pragma once

#include <cstdint>

extern "C" {
#include "FFmpeg/libavutil/frame.h"
}

/**
 * 持有一个解码后的AVFrame。frame为空并带有FLAG_EOS时表示流结束。
 *
 * 注意：硬解帧的数据属于解码器，必须在解码器关闭之前销毁。
 */
class FrameWrapper {
public:
    /// frame->time_base 必须已经设置好
    explicit FrameWrapper(AVFrame *frame, int flags = 0);
    FrameWrapper(const FrameWrapper &) = delete;
    FrameWrapper &operator=(const FrameWrapper &) = delete;
    ~FrameWrapper();

    bool isEOS() const;

    const AVFrame *frame() const { return _frame; }
    uint8_t *const *data() const;
    const int *linesize() const;
    /// 微秒
    int64_t pts() const { return _pts; }
    int format() const;

    // video
    int width() const;
    int height() const;

    // audio
    int sampleCount() const;
    int sampleRate() const;
    int channels() const;

private:
    AVFrame *_frame = nullptr;
    int64_t _pts = 0;
    int _flags = 0;
};
