#pragma once

#include "model/VideoFormat.h"

extern "C" {
#include "FFmpeg/libavcodec/codec_par.h"
#include "FFmpeg/libavutil/buffer.h"
}

class IVideoStreamCallback {
public:
    virtual ~IVideoStreamCallback() = default;

    /**
     * 即将打开视频解码器。
     * @return 硬解使用的AVHWDeviceContext引用，所有权转移给解码层。返回空则使用软解
     */
    virtual AVBufferRef *onPrepareHWDevice(const AVCodecParameters *params) = 0;

    /// 解码器已经打开，格式确定
    virtual void onFormatChanged(const VideoFormat *format) = 0;
};
