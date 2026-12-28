//
// Created by 祖国瑞 on 2022/9/27.
//

#pragma once

#include <cstdint>

extern "C" {
#include "FFmpeg/libavutil/channel_layout.h"
#include "FFmpeg/libavutil/samplefmt.h"
#include "FFmpeg/libswresample/swresample.h"
}

/// 音频重采样、声道混合和采样格式转换
class AudioConverter {
public:
    AudioConverter() = default;
    ~AudioConverter();
    AudioConverter(const AudioConverter &) = delete;
    AudioConverter &operator=(const AudioConverter &) = delete;

    bool setFormat(int srcSampleRate, const AVChannelLayout &srcLayout, AVSampleFormat srcSampleFormat,
                   int dstSampleRate, const AVChannelLayout &dstLayout, AVSampleFormat dstSampleFormat);

    void reset();

    /// 转换inputSamples个采样（每声道）最多会得到多少个采样，用来分配输出缓存
    int getMaxOutputSamples(int inputSamples) const;

    /// @return 实际输出的每声道采样数，负数表示出错
    int convert(const uint8_t *const *input, int inputSamples, uint8_t *const *output, int outputCapacity);

private:
    SwrContext *swrContext = nullptr;
};
