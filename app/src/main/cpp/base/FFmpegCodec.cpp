//
// Created by 祖国瑞 on 2022/9/19.
//

#include "FFmpegCodec.h"
#include "platform/Log.h"

#define TAG "FFmpegCodec"

static const int ERROR_NOT_INIT = AVERROR(EINVAL);

FFmpegCodec::~FFmpegCodec() {
    release();
}

const char *FFmpegCodec::getName() {
    return codec ? codec->name : "Not init";
}

bool FFmpegCodec::init(const AVCodecParameters *params, AVRational timeBase, AVBufferRef *hwDevice, bool isEncoder) {
    release();
    _isEncoder = isEncoder;

    if (hwDevice) {
        AVHWDeviceType deviceType = ((AVHWDeviceContext *) hwDevice->data)->type;
        const AVCodec *target = findHWCodec(params->codec_id, deviceType, &hwPixFormat);
        if (!target) {
            LOGW(TAG, "no %s codec for %s", av_hwdevice_get_type_name(deviceType), avcodec_get_name(params->codec_id));
            return false;
        }
        if (!openCodec(target, params, timeBase, hwDevice)) {
            release();
            return false;
        }
        codecType = CodecType::HW;
        return true;
    }

    const AVCodec *target = findSWCodec(params->codec_id);
    if (!target) {
        LOGE(TAG, "no software codec for %s", avcodec_get_name(params->codec_id));
        return false;
    }
    if (!openCodec(target, params, timeBase, nullptr)) {
        release();
        return false;
    }
    codecType = CodecType::SW;
    return true;
}

const AVCodec *FFmpegCodec::findHWCodec(AVCodecID codecId, AVHWDeviceType deviceType, AVPixelFormat *pixFormat) const {
    // 有的平台硬件解码器是独立的AVCodec（例如xxx_mediacodec），有的挂在软解的hwaccel上（例如VideoToolbox），
    // 遍历所有AVCodec并检查它支持的硬件设备类型，两种情况都能覆盖。
    void *opaque = nullptr;
    const AVCodec *c;
    while ((c = av_codec_iterate(&opaque)) != nullptr) {
        if (c->id != codecId || (_isEncoder ? !av_codec_is_encoder(c) : !av_codec_is_decoder(c))) {
            continue;
        }
        const AVCodecHWConfig *config;
        for (int i = 0; (config = avcodec_get_hw_config(c, i)) != nullptr; i++) {
            if ((config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) && config->device_type == deviceType) {
                *pixFormat = config->pix_fmt;
                return c;
            }
        }
    }
    return nullptr;
}

const AVCodec *FFmpegCodec::findSWCodec(AVCodecID codecId) const {
    void *opaque = nullptr;
    const AVCodec *c;
    while ((c = av_codec_iterate(&opaque)) != nullptr) {
        if (c->id == codecId && (_isEncoder ? av_codec_is_encoder(c) : av_codec_is_decoder(c)) &&
            !(c->capabilities & (AV_CODEC_CAP_HARDWARE | AV_CODEC_CAP_EXPERIMENTAL))) {
            return c;
        }
    }
    return _isEncoder ? avcodec_find_encoder(codecId) : avcodec_find_decoder(codecId);
}

AVPixelFormat FFmpegCodec::getHWFormat(AVCodecContext *ctx, const AVPixelFormat *pixFmts) {
    const auto *self = static_cast<const FFmpegCodec *>(ctx->opaque);
    for (const AVPixelFormat *p = pixFmts; *p != AV_PIX_FMT_NONE; p++) {
        if (*p == self->hwPixFormat) {
            return *p;
        }
    }
    LOGE(TAG, "failed to get HW surface format");
    return AV_PIX_FMT_NONE;
}

bool FFmpegCodec::openCodec(const AVCodec *target, const AVCodecParameters *params, AVRational timeBase, AVBufferRef *hwDevice) {
    codec = target;
    codecCtx = avcodec_alloc_context3(target);
    if (!codecCtx) {
        LOGE(TAG, "failed to alloc codec context");
        return false;
    }

    int ret = avcodec_parameters_to_context(codecCtx, params);
    if (ret < 0) {
        LOGE(TAG, "copy codec params failed, err = %s", av_err2str(ret));
        return false;
    }

    // 硬件解码器会用它把时间戳换算成微秒，渲染端依靠这个时间戳匹配图像
    codecCtx->pkt_timebase = timeBase;

    if (hwDevice) {
        codecCtx->opaque = this;
        codecCtx->get_format = getHWFormat;
        codecCtx->hw_device_ctx = av_buffer_ref(hwDevice);
        if (!codecCtx->hw_device_ctx) {
            return false;
        }
    } else if (params->codec_type == AVMEDIA_TYPE_VIDEO) {
        // 0表示由FFmpeg根据核心数决定
        codecCtx->thread_count = 0;
    }

    ret = avcodec_open2(codecCtx, target, nullptr);
    if (ret < 0) {
        LOGE(TAG, "open codec %s failed, err = %s", target->name, av_err2str(ret));
        return false;
    }
    LOGI(TAG, "open codec %s success", target->name);
    return true;
}

void FFmpegCodec::release() {
    if (codecCtx) {
        LOGD(TAG, "release, codec = %s", getName());
    }
    // 同时会释放hw_device_ctx的引用
    avcodec_free_context(&codecCtx);
    codec = nullptr;
    codecType = CodecType::UNKNOWN;
    hwPixFormat = AV_PIX_FMT_NONE;
}

int FFmpegCodec::sendPacket(const AVPacket *packet) {
    return codecCtx ? avcodec_send_packet(codecCtx, packet) : ERROR_NOT_INIT;
}

int FFmpegCodec::receiveFrame(AVFrame *frame) {
    return codecCtx ? avcodec_receive_frame(codecCtx, frame) : ERROR_NOT_INIT;
}

int FFmpegCodec::sendFrame(const AVFrame *frame) {
    return codecCtx ? avcodec_send_frame(codecCtx, frame) : ERROR_NOT_INIT;
}

int FFmpegCodec::receivePacket(AVPacket *packet) {
    return codecCtx ? avcodec_receive_packet(codecCtx, packet) : ERROR_NOT_INIT;
}

void FFmpegCodec::flush() {
    if (codecCtx) {
        avcodec_flush_buffers(codecCtx);
    }
}

CodecType FFmpegCodec::getCodecType() {
    return codecType;
}

AVPixelFormat FFmpegCodec::getPixelFormat() {
    if (codecType == CodecType::HW) {
        return hwPixFormat;
    }
    return codecCtx ? codecCtx->pix_fmt : AV_PIX_FMT_NONE;
}

AVSampleFormat FFmpegCodec::getSampleFormat() {
    return codecCtx ? codecCtx->sample_fmt : AV_SAMPLE_FMT_NONE;
}

bool FFmpegCodec::isEncoder() {
    return _isEncoder;
}
