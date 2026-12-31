//
// Created by 祖国瑞 on 2022/12/7.
//

#pragma once

#include <cstdint>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <android/native_window.h>

extern "C" {
#include "FFmpeg/libavutil/pixfmt.h"
}

class EGLWindow {
public:
    EGLWindow() = default;
    ~EGLWindow();
    EGLWindow(const EGLWindow &) = delete;
    EGLWindow &operator=(const EGLWindow &) = delete;

    /**
     * 创建EGL环境并绑定到当前线程。
     * @param bitDepth 视频位深，大于8时使用RGBA1010102
     * @param colorTrc 视频的传输特性。PQ和HLG会按HDR输出，设备不支持时退回普通输出。
     *                 Android 14才开始支持HLG窗口，之前的系统上HLG视频会创建PQ窗口，需要自己把画面转换成PQ，
     *                 见getOutputTrc
     */
    bool create(ANativeWindow *nativeWindow, int bitDepth, AVColorTransferCharacteristic colorTrc);

    void release();

    /**
     * 显示画好的内容。
     * @param presentTimeNS 希望什么时候显示（steady_clock），系统会在不早于它的第一个vsync显示。0表示尽快显示
     */
    bool swapBuffer(int64_t presentTimeNS = 0);

    bool isReady() const;

    /// 窗口实际的传输特性，可能和视频的不一样。PQ或HLG，普通窗口为AVCOL_TRC_UNSPECIFIED
    AVColorTransferCharacteristic getOutputTrc() const;

    /// 查询Surface当前的尺寸
    bool getSize(int &width, int &height) const;

private:
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    AVColorTransferCharacteristic outputTrc = AVCOL_TRC_UNSPECIFIED;
    /// 不支持时为空，画面总是尽快显示
    PFNEGLPRESENTATIONTIMEANDROIDPROC setPresentationTime = nullptr;

    bool createWithConfig(ANativeWindow *nativeWindow, int colorSize, int alphaSize, EGLint colorSpace);
    bool chooseConfig(int colorSize, int alphaSize, EGLConfig &config) const;
};
