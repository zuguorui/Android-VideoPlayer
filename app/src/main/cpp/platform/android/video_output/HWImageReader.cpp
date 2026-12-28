#include "HWImageReader.h"

#include <chrono>

#include <android/hardware_buffer.h>

#include "platform/Log.h"

extern "C" {
#include "FFmpeg/libavutil/hwcontext.h"
#include "FFmpeg/libavutil/hwcontext_mediacodec.h"
}

#define TAG "HWImageReader"

using namespace std;

/// 等待图像从解码器到达的时间
static constexpr auto ACQUIRE_TIMEOUT = chrono::milliseconds(50);
/// 时间戳经过流的时间基换算会有舍入误差
static constexpr int64_t PTS_TOLERANCE_NS = 1000 * 1000;

shared_ptr<HWImageReader> HWImageReader::create(int width, int height) {
    shared_ptr<HWImageReader> self(new HWImageReader());
    return self->init(width, height) ? self : nullptr;
}

bool HWImageReader::init(int width, int height) {
    // 除了渲染端持有的，还要能取出正在等待的那一张，以及一张迟到的旧图
    const int maxImages = MAX_HELD_IMAGES + 2;
    // PRIVATE：具体的像素格式由解码器决定，10bit的视频也可以直接输出
    media_status_t ret = AImageReader_newWithUsage(width, height, AIMAGE_FORMAT_PRIVATE,
                                                   AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, maxImages, &reader);
    if (ret != AMEDIA_OK) {
        LOGE(TAG, "AImageReader_newWithUsage failed, %dx%d, ret = %d", width, height, ret);
        reader = nullptr;
        return false;
    }
    AImageReader_ImageListener listener{this, onImageAvailable};
    AImageReader_setImageListener(reader, &listener);

    // window属于reader，不需要单独释放
    ret = AImageReader_getWindow(reader, &window);
    if (ret != AMEDIA_OK) {
        LOGE(TAG, "AImageReader_getWindow failed, ret = %d", ret);
        return false;
    }
    return true;
}

HWImageReader::~HWImageReader() {
    LOGD(TAG, "~HWImageReader");
    if (reader) {
        AImageReader_setImageListener(reader, nullptr);
        AImageReader_delete(reader);
    }
}

AVBufferRef *HWImageReader::createDevice(const shared_ptr<HWImageReader> &reader) {
    AVBufferRef *device = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_MEDIACODEC);
    if (!device) {
        return nullptr;
    }
    auto *deviceCtx = (AVHWDeviceContext *) device->data;
    auto *mediaCodecCtx = (AVMediaCodecDeviceContext *) deviceCtx->hwctx;
    // 注意：native_window只在FFmpeg使用NDK方式的MediaCodec时可用。
    // 没有调用av_jni_set_java_vm时FFmpeg会自动选择NDK方式，所以不要调用它。
    mediaCodecCtx->native_window = reader->window;

    deviceCtx->user_opaque = new shared_ptr<HWImageReader>(reader);
    deviceCtx->free = [](AVHWDeviceContext *ctx) {
        delete static_cast<shared_ptr<HWImageReader> *>(ctx->user_opaque);
        ctx->user_opaque = nullptr;
    };

    int ret = av_hwdevice_ctx_init(device);
    if (ret < 0) {
        LOGE(TAG, "av_hwdevice_ctx_init failed, err = %s", av_err2str(ret));
        av_buffer_unref(&device);
        return nullptr;
    }
    return device;
}

void HWImageReader::onImageAvailable(void *context, AImageReader *) {
    auto *self = static_cast<HWImageReader *>(context);
    {
        lock_guard<std::mutex> lock(self->mutex);
        self->arrivedCount++;
    }
    self->imageCond.notify_all();
}

AImage *HWImageReader::acquire(AVMediaCodecBuffer *buffer, int64_t ptsUS) {
    int ret = av_mediacodec_release_buffer(buffer, 1);
    if (ret < 0) {
        // seek之后，旧的buffer已经失效
        LOGW(TAG, "release codec buffer failed, err = %s", av_err2str(ret));
        return nullptr;
    }

    const int64_t targetNS = ptsUS * 1000;
    const auto deadline = chrono::steady_clock::now() + ACQUIRE_TIMEOUT;
    AImage *result = nullptr;
    while (true) {
        uint64_t seenCount;
        {
            lock_guard<std::mutex> lock(mutex);
            seenCount = arrivedCount;
        }

        AImage *image = nullptr;
        media_status_t status = AImageReader_acquireNextImage(reader, &image);
        if (status == AMEDIA_OK && image) {
            if (result) {
                AImage_delete(result);
            }
            result = image;
            int64_t timestamp = 0;
            AImage_getTimestamp(image, &timestamp);
            if (llabs(timestamp - targetNS) <= PTS_TOLERANCE_NS) {
                return result;
            }
            // 之前等待超时的图像迟到了，跳过它继续等
            continue;
        }
        if (status != AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE) {
            LOGE(TAG, "acquireNextImage failed, status = %d", status);
            return result;
        }

        unique_lock<std::mutex> lock(mutex);
        if (!imageCond.wait_until(lock, deadline, [&] { return arrivedCount != seenCount; })) {
            LOGW(TAG, "wait image timeout, pts = %.3f s", ptsUS / 1000000.0);
            return result;
        }
    }
}

void HWImageReader::drain() {
    AImage *image = nullptr;
    while (AImageReader_acquireNextImage(reader, &image) == AMEDIA_OK && image) {
        AImage_delete(image);
        image = nullptr;
    }
}
