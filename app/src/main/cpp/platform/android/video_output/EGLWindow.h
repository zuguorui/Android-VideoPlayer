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

    /**
     * 更换窗口，保留EGLContext，所以纹理等GL资源仍然有效。必须先调用过create。
     * @param nativeWindow 为空时不绑定任何窗口，EGLContext仍是当前线程的，可以更新纹理，但不能绘制
     * @return 失败时应调用release，之后重新create
     */
    bool setWindow(ANativeWindow *nativeWindow);

    void release();

    /**
     * 显示画好的内容。
     * @param presentTimeNS 希望什么时候显示（steady_clock），系统会在不早于它的第一个vsync显示。0表示尽快显示
     */
    bool swapBuffer(int64_t presentTimeNS = 0);

    /// 有窗口可以显示
    bool isReady() const;

    bool hasContext() const;

    /// 窗口实际的传输特性，可能和视频的不一样。PQ或HLG，普通窗口为AVCOL_TRC_UNSPECIFIED
    AVColorTransferCharacteristic getOutputTrc() const;

    /// 查询Surface当前的尺寸
    bool getSize(int &width, int &height) const;

private:
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    /// 创建时使用的配置和色彩空间，更换窗口时沿用
    EGLConfig config = nullptr;
    EGLint colorSpace = EGL_NONE;
    AVColorTransferCharacteristic outputTrc = AVCOL_TRC_UNSPECIFIED;
    /// 不支持时为空，画面总是尽快显示
    PFNEGLPRESENTATIONTIMEANDROIDPROC setPresentationTime = nullptr;

    bool createWithConfig(ANativeWindow *nativeWindow, int colorSize, int alphaSize, EGLint preferredColorSpace);
    bool chooseConfig(int colorSize, int alphaSize, EGLConfig &result) const;
    /// 按config和colorSpace创建surface，不绑定
    bool createSurface(ANativeWindow *nativeWindow);
    void destroySurface();
};
