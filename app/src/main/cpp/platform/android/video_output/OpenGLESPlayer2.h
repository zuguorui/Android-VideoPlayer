//
// Created by incus on 2020-04-21.
//

#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#include <android/native_window.h>

#include "GLESRender.h"
#include "HWImageReader.h"
#include "VsyncSource.h"
#include "interface/IVideoOutput.h"

/**
 * 基于OpenGL ES的视频输出。渲染线程跟随vsync，每次取一帧来显示。
 */
class OpenGLESPlayer2 : public IVideoOutput, private IVsyncListener {
public:
    /// 会增加window的引用计数，直到析构
    explicit OpenGLESPlayer2(ANativeWindow *window);
    ~OpenGLESPlayer2() override;
    OpenGLESPlayer2(const OpenGLESPlayer2 &) = delete;
    OpenGLESPlayer2 &operator=(const OpenGLESPlayer2 &) = delete;

    AVBufferRef *prepareHWDevice(const AVCodecParameters *params) override;

    bool open(const VideoFormat &format, const VideoOutputCallback &callback) override;

    void close() override;

    void resume() override;

    void pause() override;

    void flush() override;

    void redraw() override;

    void setSurface(void *surface) override;

    void setScreenSize(int width, int height) override;

    void setScaleType(ScaleType type) override;

private:
    /// 没有地方显示时为空，由wakeMutex保护
    ANativeWindow *window = nullptr;
    std::shared_ptr<HWImageReader> imageReader;
    VideoFormat videoFormat;
    VideoOutputCallback callback;

    std::thread *renderThread = nullptr;

    /// 用来唤醒渲染线程，保护window、windowChanged、wakeRequested和vsync相关的成员
    std::mutex wakeMutex;
    std::condition_variable wakeCond;
    bool wakeRequested = false;
    /// 渲染线程换完窗口后恢复为false，并通过windowCond通知
    bool windowChanged = false;
    std::condition_variable windowCond;
    bool vsyncArrived = false;
    int64_t vsyncTimeNS = 0;
    int64_t vsyncPeriodNS = 0;

    std::atomic_bool exitFlag{false};
    std::atomic_bool running{false};
    std::atomic_bool needRedraw{false};
    std::atomic_int screenWidth{0};
    std::atomic_int screenHeight{0};
    std::atomic<ScaleType> scaleType{ScaleType::FIT};

    /// 渲染一帧期间持有，flush通过它等待渲染结束
    std::mutex renderMutex;

    // 以下只在渲染线程访问，lastFrameTimeNS由renderMutex保护
    GLESRender *render = nullptr;
    int failedCount = 0;
    /// 最近一次显示视频帧的时间，0表示还没有显示过，或者刚刚seek
    int64_t lastFrameTimeNS = 0;

    void wakeUp();

    void renderLoop();

    /// 在渲染线程里换成新的窗口
    void applyWindowChange();

    void onVsync(int64_t timeNS, int64_t periodNS) override;

    /// timeNS：用来选帧的时间；presentTimeNS：希望什么时候显示，0表示尽快
    void renderFrame(int64_t timeNS, int64_t presentTimeNS);
};
