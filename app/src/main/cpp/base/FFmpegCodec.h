//
// Created by 祖国瑞 on 2022/9/19.
//

#pragma once

#include "interface/ICodec.h"

extern "C" {
#include "FFmpeg/libavcodec/avcodec.h"
#include "FFmpeg/libavutil/hwcontext.h"
}

/**
 * FFmpeg编解码器封装。
 *
 * 不包含任何平台相关代码：是否硬解、用哪种硬件设备，完全由传入的hwDevice决定。
 */
class FFmpegCodec : public ICodec {
public:

    FFmpegCodec() = default;

    ~FFmpegCodec() override;

    const char *getName() override;

    bool init(const AVCodecParameters *params, AVRational timeBase, AVBufferRef *hwDevice, bool isEncoder) override;

    void release() override;

    int sendPacket(const AVPacket *packet) override;

    int receiveFrame(AVFrame *frame) override;

    int sendFrame(const AVFrame *frame) override;

    int receivePacket(AVPacket *packet) override;

    bool isEncoder() override;

    void flush() override;

    CodecType getCodecType() override;

    AVPixelFormat getPixelFormat() override;

    AVSampleFormat getSampleFormat() override;

private:

    AVCodecContext *codecCtx = nullptr;
    const AVCodec *codec = nullptr;
    CodecType codecType = CodecType::UNKNOWN;

    bool _isEncoder = false;

    AVPixelFormat hwPixFormat = AV_PIX_FMT_NONE;

    bool openCodec(const AVCodec *target, const AVCodecParameters *params, AVRational timeBase, AVBufferRef *hwDevice);

    const AVCodec *findHWCodec(AVCodecID codecId, AVHWDeviceType deviceType, AVPixelFormat *pixFormat) const;

    const AVCodec *findSWCodec(AVCodecID codecId) const;

    static AVPixelFormat getHWFormat(AVCodecContext *ctx, const AVPixelFormat *pixFmts);
};
