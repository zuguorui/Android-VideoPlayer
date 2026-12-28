//
// Created by incus on 2020-04-21.
//

#include "OpenGLESPlayer2.h"

#include <chrono>

#include "platform/Log.h"

#define TAG "OpenGLESPlayer2"

using namespace std;

/// 画面更新很少时，系统会降低vsync回调的频率（实测间隔可达80ms）。超过这个时间没有回调就主动检查一次，避免显示滞后
static constexpr auto VSYNC_TIMEOUT = chrono::milliseconds(20);

OpenGLESPlayer2::OpenGLESPlayer2(ANativeWindow *window) : window(window) {
    ANativeWindow_acquire(window);
}

OpenGLESPlayer2::~OpenGLESPlayer2() {
    close();
    ANativeWindow_release(window);
}

AVBufferRef *OpenGLESPlayer2::prepareHWDevice(const AVCodecParameters *params) {
    if (params->width <= 0 || params->height <= 0) {
        return nullptr;
    }
    imageReader = HWImageReader::create(params->width, params->height);
    return imageReader ? HWImageReader::createDevice(imageReader) : nullptr;
}

bool OpenGLESPlayer2::open(const VideoFormat &format, const VideoOutputCallback &cb) {
    close();

    if (!GLESRender::isFormatSupported(format.isHardware() ? format.hwPixelFormat : format.pixelFormat)) {
        LOGE(TAG, "unsupported pixel format: %s", av_get_pix_fmt_name(format.pixelFormat));
        return false;
    }
    if (!format.isHardware()) {
        // 准备了硬解，但最后退回了软解
        imageReader.reset();
    } else if (!imageReader) {
        LOGE(TAG, "hardware frame without image reader");
        return false;
    }

    videoFormat = format;
    callback = cb;
    exitFlag = false;

    renderThread = new thread(&OpenGLESPlayer2::renderLoop, this);
    return true;
}

void OpenGLESPlayer2::close() {
    if (!renderThread) {
        return;
    }
    VsyncSource::instance().removeListener(this);
    exitFlag = true;
    wakeUp();
    renderThread->join();
    delete renderThread;
    renderThread = nullptr;
    running = false;
    callback = VideoOutputCallback();
}

void OpenGLESPlayer2::wakeUp() {
    {
        lock_guard<mutex> lock(wakeMutex);
        wakeRequested = true;
    }
    wakeCond.notify_one();
}

void OpenGLESPlayer2::resume() {
    running = true;
    VsyncSource::instance().addListener(this);
    wakeUp();
}

void OpenGLESPlayer2::pause() {
    VsyncSource::instance().removeListener(this);
    running = false;
}

void OpenGLESPlayer2::flush() {
    lock_guard<mutex> lock(renderMutex);
    if (imageReader) {
        imageReader->drain();
    }
}

void OpenGLESPlayer2::setScreenSize(int width, int height) {
    screenWidth = width;
    screenHeight = height;
    needRedraw = true;
    wakeUp();
}

void OpenGLESPlayer2::setScaleType(ScaleType type) {
    scaleType = type;
    needRedraw = true;
    wakeUp();
}

void OpenGLESPlayer2::renderLoop() {
    LOGD(TAG, "render loop start");
    GLESRender glesRender;
    glesRender.config(window, videoFormat, imageReader);
    render = &glesRender;
    failedCount = 0;

    while (!exitFlag) {
        if (needRedraw.exchange(false)) {
            lock_guard<mutex> lock(renderMutex);
            render->setScreenSize(screenWidth, screenHeight);
            render->setScaleType(scaleType);
            render->redraw();
        }

        bool shouldRender;
        {
            unique_lock<mutex> lock(wakeMutex);
            auto awake = [this] { return wakeRequested || vsyncArrived; };
            bool timeout = false;
            if (running) {
                timeout = !wakeCond.wait_for(lock, VSYNC_TIMEOUT, awake);
            } else {
                wakeCond.wait(lock, awake);
            }
            shouldRender = vsyncArrived || timeout;
            wakeRequested = false;
            vsyncArrived = false;
        }
        if (shouldRender && running && !exitFlag) {
            renderFrame();
        }
    }

    render = nullptr;
    // GL资源和图像必须在这个线程释放
    glesRender.release();
    LOGD(TAG, "render loop exit");
}

void OpenGLESPlayer2::onVsync() {
    {
        lock_guard<mutex> lock(wakeMutex);
        vsyncArrived = true;
    }
    wakeCond.notify_one();
}

void OpenGLESPlayer2::renderFrame() {
    lock_guard<mutex> lock(renderMutex);
    FrameWrapper *frame = callback.requireVideo(callback.userData);
    if (!frame) {
        return;
    }
    if (render->refresh(frame)) {
        failedCount = 0;
    } else if (failedCount++ % 60 == 0) {
        // Surface销毁后（例如退到后台）每一帧都会失败，避免刷屏
        LOGW(TAG, "render frame failed, count = %d", failedCount);
    }
    // 即使渲染失败也要更新时钟，保证播放可以继续
    callback.updatePtsUS(callback.userData, frame->pts());
    delete frame;
}
