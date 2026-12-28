//
// Created by 祖国瑞 on 2022/12/7.
//

#include "EGLWindow.h"

#include <cstring>
#include <vector>

#include "platform/Log.h"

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

    if (bitDepth > 8) {
        EGLint colorSpace = EGL_NONE;
        if (colorTrc == AVCOL_TRC_SMPTE2084 && hasExtension(display, "EGL_EXT_gl_colorspace_bt2020_pq")) {
            colorSpace = EGL_GL_COLORSPACE_BT2020_PQ_EXT;
        } else if (colorTrc == AVCOL_TRC_ARIB_STD_B67 && hasExtension(display, "EGL_EXT_gl_colorspace_bt2020_hlg")) {
            colorSpace = EGL_GL_COLORSPACE_BT2020_HLG_EXT;
        }
        if (createWithConfig(nativeWindow, 10, 2, colorSpace)) {
            LOGI(TAG, "create 10bit window, colorSpace = 0x%x", colorSpace);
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

bool EGLWindow::chooseConfig(int colorSize, int alphaSize, EGLConfig &config) const {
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
            config = configs[i];
            return true;
        }
    }
    return false;
}

bool EGLWindow::createWithConfig(ANativeWindow *nativeWindow, int colorSize, int alphaSize, EGLint colorSpace) {
    EGLConfig config;
    if (!chooseConfig(colorSize, alphaSize, config)) {
        LOGW(TAG, "no config for %d bit", colorSize);
        return false;
    }

    EGLint format = 0;
    eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &format);
    ANativeWindow_setBuffersGeometry(nativeWindow, 0, 0, format);

    const EGLint contextAttrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttrs);

    const EGLint hdrAttrs[] = {EGL_GL_COLORSPACE_KHR, colorSpace, EGL_NONE};
    if (context != EGL_NO_CONTEXT) {
        surface = eglCreateWindowSurface(display, config, nativeWindow, colorSpace != EGL_NONE ? hdrAttrs : nullptr);
        if (surface == EGL_NO_SURFACE && colorSpace != EGL_NONE) {
            LOGW(TAG, "create HDR surface failed, err = 0x%x", eglGetError());
            surface = eglCreateWindowSurface(display, config, nativeWindow, nullptr);
        }
    }

    if (surface != EGL_NO_SURFACE && eglMakeCurrent(display, surface, surface, context)) {
        return true;
    }

    LOGE(TAG, "create EGL window failed, err = 0x%x", eglGetError());
    if (surface != EGL_NO_SURFACE) {
        eglDestroySurface(display, surface);
        surface = EGL_NO_SURFACE;
    }
    if (context != EGL_NO_CONTEXT) {
        eglDestroyContext(display, context);
        context = EGL_NO_CONTEXT;
    }
    return false;
}

void EGLWindow::release() {
    if (display == EGL_NO_DISPLAY) {
        return;
    }
    // 要先解除绑定，否则销毁会被推迟，Surface一直被占用
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (surface != EGL_NO_SURFACE) {
        eglDestroySurface(display, surface);
        surface = EGL_NO_SURFACE;
    }
    if (context != EGL_NO_CONTEXT) {
        eglDestroyContext(display, context);
        context = EGL_NO_CONTEXT;
    }
    // display是进程内共享的，不调用eglTerminate
    eglReleaseThread();
    display = EGL_NO_DISPLAY;
}

bool EGLWindow::swapBuffer() {
    return isReady() && eglSwapBuffers(display, surface);
}

bool EGLWindow::isReady() const {
    return display != EGL_NO_DISPLAY && surface != EGL_NO_SURFACE;
}

bool EGLWindow::getSize(int &width, int &height) const {
    return isReady() && eglQuerySurface(display, surface, EGL_WIDTH, &width) &&
           eglQuerySurface(display, surface, EGL_HEIGHT, &height) && width > 0 && height > 0;
}
