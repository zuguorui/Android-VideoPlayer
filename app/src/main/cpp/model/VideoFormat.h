#pragma once

extern "C" {
#include "FFmpeg/libavutil/pixdesc.h"
#include "FFmpeg/libavutil/pixfmt.h"
}

struct VideoFormat {
    int width = -1;
    int height = -1;
    /// 源（软件）像素格式。硬解时也保留，用来得知位深。
    AVPixelFormat pixelFormat = AV_PIX_FMT_NONE;
    /// 硬解时为解码器输出的硬件像素格式（例如 AV_PIX_FMT_MEDIACODEC），软解时为 NONE。
    AVPixelFormat hwPixelFormat = AV_PIX_FMT_NONE;
    int bitDepth = 8;
    AVColorSpace colorSpace = AVCOL_SPC_UNSPECIFIED;
    AVColorRange colorRange = AVCOL_RANGE_UNSPECIFIED;
    AVColorTransferCharacteristic colorTrc = AVCOL_TRC_UNSPECIFIED;
    AVColorPrimaries colorPrimaries = AVCOL_PRI_UNSPECIFIED;
    bool isHDR = false;
    int rotate = 0;

    // HDR 静态元数据，单位nit，0表示没有
    float masteringMaxLuminance = 0;
    float masteringMinLuminance = 0;
    float maxCLL = 0;
    float maxFALL = 0;

    bool isHardware() const { return hwPixelFormat != AV_PIX_FMT_NONE; }
};

inline bool videoFormatIsHDRTrc(AVColorTransferCharacteristic trc) {
    return trc == AVCOL_TRC_SMPTE2084 || trc == AVCOL_TRC_ARIB_STD_B67;
}

inline int videoFormatBitDepth(AVPixelFormat fmt) {
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(fmt);
    if (!desc || desc->nb_components <= 0) {
        return 8;
    }
    return desc->comp[0].depth;
}
