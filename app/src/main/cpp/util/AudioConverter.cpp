//
// Created by 祖国瑞 on 2022/9/27.
//

#include "AudioConverter.h"
#include "platform/Log.h"

#define TAG "AudioConverter"

AudioConverter::~AudioConverter() {
    reset();
}

bool AudioConverter::setFormat(int srcSampleRate, const AVChannelLayout &srcLayout, AVSampleFormat srcSampleFormat,
                               int dstSampleRate, const AVChannelLayout &dstLayout, AVSampleFormat dstSampleFormat) {
    reset();

    LOGD(TAG, "src: %d Hz, %d channels, %s; dst: %d Hz, %d channels, %s",
         srcSampleRate, srcLayout.nb_channels, av_get_sample_fmt_name(srcSampleFormat),
         dstSampleRate, dstLayout.nb_channels, av_get_sample_fmt_name(dstSampleFormat));

    int ret = swr_alloc_set_opts2(&swrContext, &dstLayout, dstSampleFormat, dstSampleRate,
                                  &srcLayout, srcSampleFormat, srcSampleRate, 0, nullptr);
    if (ret >= 0) {
        ret = swr_init(swrContext);
    }
    if (ret < 0) {
        LOGE(TAG, "init swr failed, err = %s", av_err2str(ret));
        reset();
        return false;
    }
    return true;
}

void AudioConverter::reset() {
    swr_free(&swrContext);
}

int AudioConverter::getMaxOutputSamples(int inputSamples) const {
    return swrContext ? swr_get_out_samples(swrContext, inputSamples) : 0;
}

int AudioConverter::convert(const uint8_t *const *input, int inputSamples, uint8_t *const *output, int outputCapacity) {
    if (!swrContext) {
        return AVERROR(EINVAL);
    }
    return swr_convert(swrContext, output, outputCapacity, input, inputSamples);
}
