//
// Created by incus on 2020-04-21.
//

#include "OpenGLESPlayer2.h"

#include <chrono>

#include "platform/Log.h"
#include "util/utils.h"

#define TAG "OpenGLESPlayer2"

using namespace std;

/// 画面更新很少时，系统会降低vsync回调的频率（实测间隔可达80ms）。超过这个时间没有回调就主动检查一次，避免显示滞后
static constexpr auto VSYNC_TIMEOUT = chrono::milliseconds(20);
/// 从vsync到画面显示至少要留的时间，包括取图像和绘制（实测最多约6ms），以及系统合成需要的提前量（约13~17ms）。
/// 留少了，送帧的时刻会落在合成的截止点附近，有的帧赶上有的赶不上，画面停留的时间就忽长忽短
static constexpr int64_t MIN_PRESENT_LEAD_NS = 23 * 1000 * 1000;

/// 超过这个时间没有新的视频帧，才单独更新字幕。正常情况下字幕跟着视频帧一起绘制，不增加额外的送帧
static constexpr int64_t SUBTITLE_REFRESH_NS = 100 * 1000 * 1000;

static int64_t choosePresentTime(int64_t vsyncTimeNS, int64_t periodNS) {
    const int64_t count = (MIN_PRESENT_LEAD_NS + periodNS - 1) / periodNS;
    // 系统会在不早于指定时间的第一个vsync显示。提前半个周期，避免微小的误差导致错过目标
    return vsyncTimeNS + count * periodNS - periodNS / 2;
}

OpenGLESPlayer2::OpenGLESPlayer2(ANativeWindow *window) : window(window) {
    ANativeWindow_acquire(window);
}

OpenGLESPlayer2::~OpenGLESPlayer2() {
    close();
    if (window) {
        ANativeWindow_release(window);
    }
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
    lastFrameTimeNS = 0;
    if (imageReader) {
        imageReader->drain();
    }
}

void OpenGLESPlayer2::redraw() {
    needRedraw = true;
    wakeUp();
}

void OpenGLESPlayer2::setSurface(void *surface) {
    auto *newWindow = static_cast<ANativeWindow *>(surface);
    if (newWindow) {
        ANativeWindow_acquire(newWindow);
    }
    ANativeWindow *oldWindow;
    {
        unique_lock<mutex> lock(wakeMutex);
        oldWindow = window;
        window = newWindow;
        if (renderThread) {
            // EGL只能在渲染线程操作，等它换完，之后才能释放旧的窗口
            windowChanged = true;
            wakeCond.notify_one();
            windowCond.wait(lock, [this] { return !windowChanged; });
        }
    }
    if (oldWindow) {
        ANativeWindow_release(oldWindow);
    }
}

void OpenGLESPlayer2::setScreenSize(int width, int height) {
    screenWidth = width;
    screenHeight = height;
    redraw();
}

void OpenGLESPlayer2::setScaleType(ScaleType type) {
    scaleType = type;
    redraw();
}

void OpenGLESPlayer2::applyWindowChange() {
    ANativeWindow *newWindow;
    {
        lock_guard<mutex> lock(wakeMutex);
        if (!windowChanged) {
            return;
        }
        newWindow = window;
    }
    {
        lock_guard<mutex> lock(renderMutex);
        render->setWindow(newWindow);
    }
    {
        lock_guard<mutex> lock(wakeMutex);
        windowChanged = false;
    }
    windowCond.notify_one();
}

void OpenGLESPlayer2::renderLoop() {
    LOGD(TAG, "render loop start");
    GLESRender glesRender;
    {
        lock_guard<mutex> lock(wakeMutex);
        glesRender.config(window, videoFormat, imageReader);
    }
    glesRender.setSubtitleProvider([this](int64_t ptsUS, int width, int height) {
        return callback.requireSubtitle(callback.userData, ptsUS, width, height);
    });
    render = &glesRender;
    failedCount = 0;
    lastFrameTimeNS = 0;

    while (!exitFlag) {
        applyWindowChange();
        if (needRedraw.exchange(false)) {
            lock_guard<mutex> lock(renderMutex);
            render->setScreenSize(screenWidth, screenHeight);
            render->setScaleType(scaleType);
            render->redraw();
        }

        bool shouldRender;
        int64_t timeNS = 0, presentTimeNS = 0;
        {
            unique_lock<mutex> lock(wakeMutex);
            auto awake = [this] { return wakeRequested || vsyncArrived || windowChanged; };
            bool timeout = false;
            if (running) {
                timeout = !wakeCond.wait_for(lock, VSYNC_TIMEOUT, awake);
            } else {
                wakeCond.wait(lock, awake);
            }
            shouldRender = vsyncArrived || timeout;
            if (vsyncArrived) {
                timeNS = vsyncTimeNS;
                presentTimeNS = choosePresentTime(vsyncTimeNS, vsyncPeriodNS);
            } else {
                timeNS = getSteadyClockMicros() * 1000;
            }
            wakeRequested = false;
            vsyncArrived = false;
        }
        if (shouldRender && running && !exitFlag) {
            renderFrame(timeNS, presentTimeNS);
        }
    }

    render = nullptr;
    // GL资源和图像必须在这个线程释放
    glesRender.release();
    LOGD(TAG, "render loop exit");
}

void OpenGLESPlayer2::onVsync(int64_t timeNS, int64_t periodNS) {
    {
        lock_guard<mutex> lock(wakeMutex);
        vsyncArrived = true;
        vsyncTimeNS = timeNS;
        vsyncPeriodNS = periodNS;
    }
    wakeCond.notify_one();
}

void OpenGLESPlayer2::renderFrame(int64_t timeNS, int64_t presentTimeNS) {
    lock_guard<mutex> lock(renderMutex);
    FrameWrapper *frame = callback.requireVideo(callback.userData, timeNS / 1000);
    if (!frame) {
        if (lastFrameTimeNS > 0 && timeNS - lastFrameTimeNS > SUBTITLE_REFRESH_NS) {
            render->refreshSubtitle(presentTimeNS);
        }
        return;
    }
    lastFrameTimeNS = timeNS;
    if (render->refresh(frame, presentTimeNS)) {
        failedCount = 0;
    } else if (failedCount++ % 60 == 0) {
        // 可能每一帧都失败，避免刷屏
        LOGW(TAG, "render frame failed, count = %d", failedCount);
    }
    // 即使渲染失败也要更新时钟，保证播放可以继续
    callback.updatePtsUS(callback.userData, frame->pts());
    delete frame;
}
