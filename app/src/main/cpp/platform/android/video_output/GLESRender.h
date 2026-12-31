//
// Created by 祖国瑞 on 2022/12/6.
//

#pragma once

#include <functional>
#include <memory>

#include <android/native_window.h>

#include "EGLWindow.h"
#include "HWImageReader.h"
#include "SubtitleLayer.h"
#include "defines/ScaleType.h"
#include "model/FrameWrapper.h"
#include "model/VideoFormat.h"
#include "render_logic/IRenderLogic.h"

/// 管理EGL环境，并根据帧的像素格式选择渲染逻辑。所有方法都必须在同一个线程调用。
class GLESRender {
public:
    /// 取要叠加的字幕，参数见VideoOutputCallback::requireSubtitle
    using SubtitleProvider = std::function<std::shared_ptr<const SubtitleOverlay>(int64_t ptsUS, int width, int height)>;

    GLESRender() = default;
    ~GLESRender();
    GLESRender(const GLESRender &) = delete;
    GLESRender &operator=(const GLESRender &) = delete;

    /// imageReader: 硬解时提供图像，软解时为空
    void config(ANativeWindow *window, const VideoFormat &format, std::shared_ptr<HWImageReader> imageReader);

    /// 更换窗口并重绘当前的画面。为空时只更新画面内容，不显示
    void setWindow(ANativeWindow *window);

    void setScreenSize(int width, int height);

    void setScaleType(ScaleType type);

    void setSubtitleProvider(SubtitleProvider provider);

    /// 显示一帧，presentTimeNS见EGLWindow::swapBuffer。
    /// 第一帧到来时才创建EGL环境，因为只有此时格式才是确定的
    bool refresh(const FrameWrapper *frame, int64_t presentTimeNS);

    /// 重新绘制当前的画面，用于尺寸或缩放方式变化后
    void redraw();

    /// 没有新的视频帧时单独更新字幕，字幕有变化才重新绘制
    void refreshSubtitle(int64_t presentTimeNS);

    void release();

    static bool isFormatSupported(AVPixelFormat format);

private:
    /// 没有地方显示时为空
    ANativeWindow *window = nullptr;
    VideoFormat videoFormat;
    std::shared_ptr<HWImageReader> imageReader;

    int screenWidth = 0;
    int screenHeight = 0;
    ScaleType scaleType = ScaleType::FIT;

    EGLWindow eglWindow;
    /// 创建EGL环境时使用的参数，变化后需要重建
    int windowBitDepth = 0;
    AVColorTransferCharacteristic windowColorTrc = AVCOL_TRC_UNSPECIFIED;

    IRenderLogic *renderLogic = nullptr;
    int renderFormat = AV_PIX_FMT_NONE;
    /// renderLogic里是否已经有画面
    bool hasContent = false;
    int64_t contentPtsUS = 0;
    int frameWidth = 0;
    int frameHeight = 0;

    SubtitleProvider subtitleProvider;
    std::unique_ptr<SubtitleLayer> subtitleLayer;
    /// 当前画面上的字幕
    std::shared_ptr<const SubtitleOverlay> subtitle;

    bool prepareWindow(const FrameWrapper *frame);
    bool prepareRenderLogic(const FrameWrapper *frame);
    void releaseRenderLogic();
    bool drawAndSwap(int64_t presentTimeNS = 0);
    void getOutputSize(int &width, int &height) const;
    /// 视频画面在屏幕上可见的区域
    bool getDisplayRect(int &left, int &top, int &width, int &height) const;
    void updateSubtitle(int64_t ptsUS);
    void drawSubtitle();
};
