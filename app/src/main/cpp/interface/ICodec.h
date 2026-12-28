//
// Created by 祖国瑞 on 2022/9/19.
//

#pragma once

#include "defines/CodecType.h"

extern "C" {
#include "FFmpeg/libavcodec/avcodec.h"
#include "FFmpeg/libavutil/buffer.h"
}

class ICodec {
public:
    virtual ~ICodec() = default;
    virtual const char *getName() = 0;

    /**
     * @param params    流参数
     * @param timeBase  流的时间基。解码器用它换算packet和frame的时间戳
     * @param hwDevice  AVHWDeviceContext的引用，为空时使用软件编解码。只借用，内部需要时自己增加引用
     * @param isEncoder 是否是编码器
     */
    virtual bool init(const AVCodecParameters *params, AVRational timeBase, AVBufferRef *hwDevice, bool isEncoder) = 0;
    virtual void release() = 0;
    // for decoder
    virtual int sendPacket(const AVPacket *packet) = 0;
    virtual int receiveFrame(AVFrame *frame) = 0;
    // for encoder
    virtual int sendFrame(const AVFrame *frame) = 0;
    virtual int receivePacket(AVPacket *packet) = 0;

    virtual void flush() = 0;
    virtual CodecType getCodecType() = 0;
    virtual AVPixelFormat getPixelFormat() = 0;
    virtual AVSampleFormat getSampleFormat() = 0;
    virtual bool isEncoder() = 0;
};
