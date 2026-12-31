//
// Created by 祖国瑞 on 2022/9/5.
//

#pragma once

#include <cstdint>
#include <memory>
#include "defines/ScaleType.h"
#include "model/FrameWrapper.h"
#include "model/VideoFormat.h"
#include "subtitle/SubtitleOverlay.h"

extern "C" {
#include "FFmpeg/libavcodec/codec_par.h"
#include "FFmpeg/libavutil/buffer.h"
}

struct VideoOutputCallback {
    void *userData = nullptr;
    /// 刚刚显示出来的视频帧时间戳
    void (*updatePtsUS)(void *userData, int64_t ptsUS) = nullptr;
    /// 取timeUS时刻应该显示的一帧，返回的对象归调用者所有。还没到时间或没有数据时返回空。
    /// timeUS使用steady_clock，应传入vsync的时间而不是当前时间，否则线程唤醒的早晚会影响选帧
    FrameWrapper *(*requireVideo)(void *userData, int64_t timeUS) = nullptr;
    /// 取叠加在画面上的字幕，没有时返回空。ptsUS是画面的时间戳，AV_NOPTS_VALUE表示使用当前的媒体时钟。
    /// width和height是视频画面在屏幕上的显示区域。不会阻塞，每次绘制都要调用
    std::shared_ptr<const SubtitleOverlay> (*requireSubtitle)(void *userData, int64_t ptsUS, int width,
                                                              int height) = nullptr;
};

/**
 * 视频输出。拉模式：open并resume之后，由输出端在自己的渲染线程里通过callback取帧。
 *
 * 硬件解码的输出目标由视频输出提供，解码层只看到AVHWDeviceContext，不关心具体平台。
 */
class IVideoOutput {
public:
    virtual ~IVideoOutput() = default;

    /**
     * 在打开解码器之前调用，为硬件解码准备输出目标。
     * @return AVHWDeviceContext的引用，归调用者所有。返回空表示不支持硬解，应使用软解
     */
    virtual AVBufferRef *prepareHWDevice(const AVCodecParameters *params) { return nullptr; }

    /// 解码器打开之后调用。不支持该格式时返回false
    virtual bool open(const VideoFormat &format, const VideoOutputCallback &callback) = 0;
    /// 返回后保证不会再调用callback，并且所有取走的帧都已释放
    virtual void close() = 0;

    virtual void resume() = 0;
    virtual void pause() = 0;

    /// 等待正在进行的渲染结束，并清除已经送出但还没有显示的图像，seek时使用
    virtual void flush() = 0;

    /// 重新绘制当前的画面，关闭字幕时使用
    virtual void redraw() = 0;

    /// 更换显示用的Surface，不影响解码。为空表示暂时没有地方显示，例如退到后台。返回后不会再使用旧的Surface
    virtual void setSurface(void *surface) = 0;
    virtual void setScreenSize(int width, int height) = 0;
    virtual void setScaleType(ScaleType type) = 0;
};
