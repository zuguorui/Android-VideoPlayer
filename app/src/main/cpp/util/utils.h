//
// Created by 祖国瑞 on 2022/9/22.
//

#ifndef ANDROID_VIDEOPLAYER_UTILS_H
#define ANDROID_VIDEOPLAYER_UTILS_H

#include <chrono>
#include <stdlib.h>
#include <string.h>
#include <vector>

extern "C" {
#include "FFmpeg/libavutil/frame.h"
#include "FFmpeg/libavcodec/packet.h"
#include "FFmpeg/libavcodec/avcodec.h"
}

/**
 * 循环移动数组里的元素。
 * step：移动步长，正数向右移动，负数向左移动
 * */
template<typename T>
void cycle_move(T *tList, int count, int step) {
    step = (step % count + count) % count;

    std::vector<T> temp(step);

    std::copy(tList + count - step, tList + count, temp.begin());

    for (int i = count - 1; i >= step; i--) {
        std::swap(tList[i], tList[i - step]);
    }

    std::copy(temp.begin(), temp.end(), tList);
}

static int64_t getSystemClockCurrentMilliseconds() {
    return std::chrono::time_point_cast<std::chrono::milliseconds>(std::chrono::system_clock::now()).time_since_epoch().count();
}

static int64_t getSystemClockCurrentMicroseconds() {
    return std::chrono::time_point_cast<std::chrono::microseconds>(std::chrono::system_clock::now()).time_since_epoch().count();
}

/// 单调时钟，不受系统时间调整影响，用于计算时间间隔
static inline int64_t getSteadyClockMicros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

#define STR_EQUAL(A, B) ( strcmp(A, B) == 0 )

/**
 * 将android MediaFormat中的MIMETYPE_*映射为FFmpeg的codecID。
 * */
static AVCodecID get_codec_id_by_mimetype(const char* mimeType) {
    if (STR_EQUAL(mimeType, "video/x-vnd.on2.vp8")) {
        return AVCodecID::AV_CODEC_ID_VP8;
    } else if (STR_EQUAL(mimeType, "video/x-vnd.on2.vp9")) {
        return AVCodecID::AV_CODEC_ID_VP9;
    } else if (STR_EQUAL(mimeType, "video/av01")) {
        return AVCodecID::AV_CODEC_ID_AV1;
    } else if (STR_EQUAL(mimeType, "video/avc")) {
        return AVCodecID::AV_CODEC_ID_H264;
    } else if (STR_EQUAL(mimeType, "video/hevc")) {
        return AVCodecID::AV_CODEC_ID_HEVC;
    } else if (STR_EQUAL(mimeType, "video/mp4v-es")) {
        return AVCodecID::AV_CODEC_ID_MPEG4;
    } else if (STR_EQUAL(mimeType, "video/3gpp")) {
        return AVCodecID::AV_CODEC_ID_H263;
    } else if (STR_EQUAL(mimeType, "video/mpeg2")) {
        return AVCodecID::AV_CODEC_ID_MPEG2VIDEO;
    } else if (STR_EQUAL(mimeType, "audio/3gpp")) {
        return AVCodecID::AV_CODEC_ID_AMR_NB;
    } else if (STR_EQUAL(mimeType, "audio/amr-wb")) {
        return AVCodecID::AV_CODEC_ID_AMR_WB;
    } else if (STR_EQUAL(mimeType, "audio/mp4a-latm")) {
        return AVCodecID::AV_CODEC_ID_AAC;
    } else if (STR_EQUAL(mimeType, "audio/flac")) {
        return AVCodecID::AV_CODEC_ID_FLAC;
    } else if (STR_EQUAL(mimeType, "audio/ac3")) {
        return AVCodecID::AV_CODEC_ID_AC3;
    } else {
        return AVCodecID::AV_CODEC_ID_NONE;
    }

}

#endif //ANDROID_VIDEOPLAYER_UTILS_H
