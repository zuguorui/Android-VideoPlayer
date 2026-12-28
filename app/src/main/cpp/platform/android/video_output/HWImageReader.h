#pragma once

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>

#include <android/native_window.h>
#include <media/NdkImageReader.h>

extern "C" {
#include "FFmpeg/libavcodec/mediacodec.h"
#include "FFmpeg/libavutil/buffer.h"
}

/**
 * MediaCodec零拷贝输出的中转站。
 *
 * MediaCodec直接把图像写到AImageReader提供的Surface里，渲染端取出AImage，
 * 通过 AHardwareBuffer -> EGLImage -> GL_TEXTURE_EXTERNAL_OES 采样，全程没有CPU拷贝。
 *
 * AVHWDeviceContext和视频输出共同持有它（shared_ptr），保证解码器关闭之前Surface一直有效。
 */
class HWImageReader {
public:
    static std::shared_ptr<HWImageReader> create(int width, int height);

    ~HWImageReader();
    HWImageReader(const HWImageReader &) = delete;
    HWImageReader &operator=(const HWImageReader &) = delete;

    /// 创建给解码器使用的AVHWDeviceContext，它会持有reader。返回的引用归调用者所有
    static AVBufferRef *createDevice(const std::shared_ptr<HWImageReader> &reader);

    /**
     * 把解码器的输出buffer送到Surface，并取回对应的图像。只能在渲染线程调用。
     * @return 归调用者所有，用AImage_delete释放。同时持有的图像不能超过MAX_HELD_IMAGES。失败返回空
     */
    AImage *acquire(AVMediaCodecBuffer *buffer, int64_t ptsUS);

    /// 丢弃还没有取走的图像
    void drain();

    /// 渲染端最多同时持有的图像数量：正在显示的和上一张
    static constexpr int MAX_HELD_IMAGES = 2;

private:
    HWImageReader() = default;

    AImageReader *reader = nullptr;
    ANativeWindow *window = nullptr;

    std::mutex mutex;
    std::condition_variable imageCond;
    /// 收到新图像的次数
    uint64_t arrivedCount = 0;

    bool init(int width, int height);

    static void onImageAvailable(void *context, AImageReader *reader);
};
