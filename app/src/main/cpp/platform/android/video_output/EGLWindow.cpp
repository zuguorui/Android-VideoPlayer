//
// Created by 祖国瑞 on 2022/12/7.
//

#include "EGLWindow.h"

#include <cstring>
#include <vector>

#include "platform/Log.h"
#include "util/utils.h"

#define TAG "EGLWindow"

using namespace std;

static bool hasExtension(EGLDisplay display, const char *name) {
    const char *extensions = eglQueryString(display, EGL_EXTENSIONS);
    if (!extensions) {
        return false;
    }
    const size_t len = strlen(name);
    for (const char *p = strstr(extensions, name); p; p = strstr(p + len, name)) {
        if ((p == extensions || p[-1] == ' ') && (p[len] == ' ' || p[len] == '\0')) {
            return true;
        }
    }
    return false;
}

/// 根据视频的传输特性选择窗口的色彩空间，不支持HDR时返回EGL_NONE
static EGLint chooseColorSpace(EGLDisplay display, AVColorTransferCharacteristic colorTrc) {
    if (colorTrc == AVCOL_TRC_ARIB_STD_B67 && hasExtension(display, "EGL_EXT_gl_colorspace_bt2020_hlg")) {
        return EGL_GL_COLORSPACE_BT2020_HLG_EXT;
    }
    // Android 14之前没有HLG窗口，用PQ窗口代替
    if ((colorTrc == AVCOL_TRC_SMPTE2084 || colorTrc == AVCOL_TRC_ARIB_STD_B67) &&
        hasExtension(display, "EGL_EXT_gl_colorspace_bt2020_pq")) {
        return EGL_GL_COLORSPACE_BT2020_PQ_EXT;
    }
    return EGL_NONE;
}

static AVColorTransferCharacteristic colorSpaceToTrc(EGLint colorSpace) {
    switch (colorSpace) {
        case EGL_GL_COLORSPACE_BT2020_PQ_EXT:
            return AVCOL_TRC_SMPTE2084;
        case EGL_GL_COLORSPACE_BT2020_HLG_EXT:
            return AVCOL_TRC_ARIB_STD_B67;
        default:
            return AVCOL_TRC_UNSPECIFIED;
    }
}

EGLWindow::~EGLWindow() {
    release();
}

bool EGLWindow::create(ANativeWindow *nativeWindow, int bitDepth, AVColorTransferCharacteristic colorTrc) {
    release();

    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr)) {
        LOGE(TAG, "init display failed, err = 0x%x", eglGetError());
        display = EGL_NO_DISPLAY;
        return false;
    }
    if (hasExtension(display, "EGL_ANDROID_presentation_time")) {
        setPresentationTime = (PFNEGLPRESENTATIONTIMEANDROIDPROC) eglGetProcAddress("eglPresentationTimeANDROID");
    }
    if (!setPresentationTime) {
        LOGW(TAG, "presentation time is not supported");
    }

    if (bitDepth > 8) {
        if (createWithConfig(nativeWindow, 10, 2, chooseColorSpace(display, colorTrc))) {
            LOGI(TAG, "create 10bit window, video trc = %d, output trc = %d", colorTrc, outputTrc);
            return true;
        }
        LOGW(TAG, "10bit window is not supported, fallback to 8bit");
    }

    if (createWithConfig(nativeWindow, 8, 8, EGL_NONE)) {
        LOGI(TAG, "create 8bit window");
        return true;
    }
    release();
    return false;
}

bool EGLWindow::chooseConfig(int colorSize, int alphaSize, EGLConfig &result) const {
    const EGLint attrs[] = {
            EGL_RED_SIZE, colorSize,
            EGL_GREEN_SIZE, colorSize,
            EGL_BLUE_SIZE, colorSize,
            EGL_ALPHA_SIZE, alphaSize,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
            EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
            EGL_NONE
    };
    EGLint count = 0;
    if (!eglChooseConfig(display, attrs, nullptr, 0, &count) || count <= 0) {
        return false;
    }
    vector<EGLConfig> configs(count);
    if (!eglChooseConfig(display, attrs, configs.data(), count, &count)) {
        return false;
    }
    // eglChooseConfig把颜色位数当作下限，并且位数多的排在前面，需要自己找完全一致的
    for (int i = 0; i < count; i++) {
        EGLint red = 0, alpha = 0;
        eglGetConfigAttrib(display, configs[i], EGL_RED_SIZE, &red);
        eglGetConfigAttrib(display, configs[i], EGL_ALPHA_SIZE, &alpha);
        if (red == colorSize && alpha == alphaSize) {
            result = configs[i];
            return true;
        }
    }
    return false;
}

bool EGLWindow::createWithConfig(ANativeWindow *nativeWindow, int colorSize, int alphaSize,
                                 EGLint preferredColorSpace) {
    if (!chooseConfig(colorSize, alphaSize, config)) {
        LOGW(TAG, "no config for %d bit", colorSize);
        return false;
    }

    const EGLint contextAttrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttrs);

    colorSpace = preferredColorSpace;
    if (context != EGL_NO_CONTEXT && !createSurface(nativeWindow) && colorSpace != EGL_NONE) {
        LOGW(TAG, "create HDR surface failed, err = 0x%x", eglGetError());
        colorSpace = EGL_NONE;
        createSurface(nativeWindow);
    }

    if (surface != EGL_NO_SURFACE && eglMakeCurrent(display, surface, surface, context)) {
        outputTrc = colorSpaceToTrc(colorSpace);
        return true;
    }

    LOGE(TAG, "create EGL window failed, err = 0x%x", eglGetError());
    destroySurface();
    if (context != EGL_NO_CONTEXT) {
        eglDestroyContext(display, context);
        context = EGL_NO_CONTEXT;
    }
    return false;
}

bool EGLWindow::createSurface(ANativeWindow *nativeWindow) {
    EGLint format = 0;
    eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &format);
    ANativeWindow_setBuffersGeometry(nativeWindow, 0, 0, format);

    const EGLint attrs[] = {EGL_GL_COLORSPACE_KHR, colorSpace, EGL_NONE};
    surface = eglCreateWindowSurface(display, config, nativeWindow, colorSpace != EGL_NONE ? attrs : nullptr);
    return surface != EGL_NO_SURFACE;
}

void EGLWindow::destroySurface() {
    if (surface != EGL_NO_SURFACE) {
        eglDestroySurface(display, surface);
        surface = EGL_NO_SURFACE;
    }
}

bool EGLWindow::setWindow(ANativeWindow *nativeWindow) {
    if (!hasContext()) {
        return false;
    }
    // 要先解除绑定才能真正销毁旧的surface。EGLContext必须留在当前线程，释放硬解图像时会用到。
    // 依赖EGL_KHR_surfaceless_context，不支持时会失败
    if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context)) {
        LOGW(TAG, "surfaceless context is not supported, err = 0x%x", eglGetError());
        return false;
    }
    destroySurface();
    if (!nativeWindow) {
        return true;
    }
    if (!createSurface(nativeWindow) || !eglMakeCurrent(display, surface, surface, context)) {
        LOGE(TAG, "change window failed, err = 0x%x", eglGetError());
        return false;
    }
    return true;
}

void EGLWindow::release() {
    outputTrc = AVCOL_TRC_UNSPECIFIED;
    if (display == EGL_NO_DISPLAY) {
        return;
    }
    // 要先解除绑定，否则销毁会被推迟，Surface一直被占用
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    destroySurface();
    if (context != EGL_NO_CONTEXT) {
        eglDestroyContext(display, context);
        context = EGL_NO_CONTEXT;
    }
    // display是进程内共享的，不调用eglTerminate
    eglReleaseThread();
    display = EGL_NO_DISPLAY;
}

bool EGLWindow::swapBuffer(int64_t presentTimeNS) {
    if (!isReady()) {
        return false;
    }
    if (setPresentationTime) {
        // 设置之后会一直保留，所以尽快显示时也要更新
        setPresentationTime(display, surface, presentTimeNS > 0 ? presentTimeNS : getSteadyClockMicros() * 1000);
    }
    return eglSwapBuffers(display, surface);
}

bool EGLWindow::isReady() const {
    return display != EGL_NO_DISPLAY && surface != EGL_NO_SURFACE;
}

bool EGLWindow::hasContext() const {
    return display != EGL_NO_DISPLAY && context != EGL_NO_CONTEXT;
}

AVColorTransferCharacteristic EGLWindow::getOutputTrc() const {
    return outputTrc;
}

bool EGLWindow::getSize(int &width, int &height) const {
    return isReady() && eglQuerySurface(display, surface, EGL_WIDTH, &width) &&
           eglQuerySurface(display, surface, EGL_HEIGHT, &height) && width > 0 && height > 0;
}
