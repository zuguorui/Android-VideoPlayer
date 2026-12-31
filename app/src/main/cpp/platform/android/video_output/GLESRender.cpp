//
// Created by 祖国瑞 on 2022/12/6.
//

#include "GLESRender.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "platform/Log.h"
#include "render_logic/OES_RenderLogic.h"
#include "render_logic/SemiPlanar_RenderLogic.h"
#include "render_logic/YUV420P_RenderLogic.h"

#define TAG "GLESRender"

GLESRender::~GLESRender() {
    release();
}

bool GLESRender::isFormatSupported(AVPixelFormat format) {
    switch (format) {
        case AV_PIX_FMT_MEDIACODEC:
        case AV_PIX_FMT_YUV420P:
        case AV_PIX_FMT_YUVJ420P:
        case AV_PIX_FMT_NV12:
        case AV_PIX_FMT_NV21:
            return true;
        default:
            return false;
    }
}

void GLESRender::config(ANativeWindow *newWindow, const VideoFormat &format, std::shared_ptr<HWImageReader> reader) {
    window = newWindow;
    videoFormat = format;
    imageReader = std::move(reader);
}

void GLESRender::setWindow(ANativeWindow *newWindow) {
    window = newWindow;
    if (!eglWindow.hasContext()) {
        // 还没有显示过画面，等第一帧到来时创建
        return;
    }
    if (!eglWindow.setWindow(window)) {
        // 整个重建，下一帧到来时恢复显示
        releaseRenderLogic();
        eglWindow.release();
        return;
    }
    LOGI(TAG, "window changed, window = %p", window);
    redraw();
}

void GLESRender::setScreenSize(int width, int height) {
    screenWidth = width;
    screenHeight = height;
}

void GLESRender::setScaleType(ScaleType type) {
    scaleType = type;
}

void GLESRender::setSubtitleProvider(SubtitleProvider provider) {
    subtitleProvider = std::move(provider);
}

bool GLESRender::prepareWindow(const FrameWrapper *frame) {
    const AVFrame *avFrame = frame->frame();
    // 硬件帧的像素格式看不出位深，使用流信息里的
    const int bitDepth = avFrame->format == AV_PIX_FMT_MEDIACODEC
                         ? videoFormat.bitDepth
                         : videoFormatBitDepth((AVPixelFormat) avFrame->format);
    // 解码器给出的信息更准确，没有时才用容器里的
    const AVColorTransferCharacteristic colorTrc =
            avFrame->color_trc != AVCOL_TRC_UNSPECIFIED ? avFrame->color_trc : videoFormat.colorTrc;

    if (eglWindow.hasContext() && bitDepth == windowBitDepth && colorTrc == windowColorTrc) {
        return true;
    }
    if (!window) {
        return false;
    }
    releaseRenderLogic();
    windowBitDepth = bitDepth;
    windowColorTrc = colorTrc;
    return eglWindow.create(window, bitDepth, colorTrc);
}

bool GLESRender::prepareRenderLogic(const FrameWrapper *frame) {
    if (renderLogic && renderFormat == frame->format()) {
        return true;
    }
    releaseRenderLogic();

    renderFormat = frame->format();
    switch (renderFormat) {
        case AV_PIX_FMT_MEDIACODEC: {
            const bool hlgToPq = windowColorTrc == AVCOL_TRC_ARIB_STD_B67 &&
                                 eglWindow.getOutputTrc() == AVCOL_TRC_SMPTE2084;
            LOGI(TAG, "hlgToPq = %d", hlgToPq);
            renderLogic = new OES_RenderLogic(imageReader, hlgToPq);
            break;
        }
        case AV_PIX_FMT_YUV420P:
        case AV_PIX_FMT_YUVJ420P:
            renderLogic = new YUV420P_RenderLogic();
            break;
        case AV_PIX_FMT_NV12:
        case AV_PIX_FMT_NV21:
            renderLogic = new SemiPlanar_RenderLogic(renderFormat == AV_PIX_FMT_NV21);
            break;
        default:
            LOGE(TAG, "unsupported pixel format: %s", av_get_pix_fmt_name((AVPixelFormat) renderFormat));
            return false;
    }
    if (!renderLogic->isReady()) {
        LOGE(TAG, "%s is not ready", renderLogic->name());
        releaseRenderLogic();
        return false;
    }
    LOGI(TAG, "use %s for %s", renderLogic->name(), av_get_pix_fmt_name((AVPixelFormat) renderFormat));
    return true;
}

bool GLESRender::refresh(const FrameWrapper *frame, int64_t presentTimeNS) {
    if (!prepareWindow(frame) || !prepareRenderLogic(frame)) {
        return false;
    }
    if (!renderLogic->update(frame)) {
        return false;
    }
    renderLogic->setFrameSize(frame->width(), frame->height());
    renderLogic->setRotation(videoFormat.rotate);
    frameWidth = frame->width();
    frameHeight = frame->height();
    contentPtsUS = frame->pts();
    hasContent = true;
    updateSubtitle(contentPtsUS);
    return drawAndSwap(presentTimeNS);
}

void GLESRender::redraw() {
    if (hasContent) {
        updateSubtitle(contentPtsUS);
        drawAndSwap();
    }
}

void GLESRender::refreshSubtitle(int64_t presentTimeNS) {
    if (!hasContent) {
        return;
    }
    const std::shared_ptr<const SubtitleOverlay> previous = subtitle;
    updateSubtitle(AV_NOPTS_VALUE);
    if (subtitle != previous) {
        drawAndSwap(presentTimeNS);
    }
}

void GLESRender::getOutputSize(int &width, int &height) const {
    width = screenWidth;
    height = screenHeight;
    if (width <= 0 || height <= 0) {
        // 外部没有设置过尺寸
        eglWindow.getSize(width, height);
    }
}

bool GLESRender::getDisplayRect(int &left, int &top, int &width, int &height) const {
    int outputWidth = 0, outputHeight = 0;
    getOutputSize(outputWidth, outputHeight);
    float scaleX, scaleY;
    if (!compute_display_scale(outputWidth, outputHeight, frameWidth, frameHeight, videoFormat.rotate, scaleType,
                               scaleX, scaleY)) {
        return false;
    }
    width = (int) std::lround((float) outputWidth * std::min(scaleX, 1.0f));
    height = (int) std::lround((float) outputHeight * std::min(scaleY, 1.0f));
    left = (outputWidth - width) / 2;
    top = (outputHeight - height) / 2;
    return true;
}

void GLESRender::updateSubtitle(int64_t ptsUS) {
    int left, top, width, height;
    if (subtitleProvider && getDisplayRect(left, top, width, height)) {
        subtitle = subtitleProvider(ptsUS, width, height);
    }
}

void GLESRender::drawSubtitle() {
    int left, top, width, height;
    if ((!subtitle && !subtitleLayer) || !getDisplayRect(left, top, width, height)) {
        return;
    }
    if (!subtitleLayer) {
        subtitleLayer = std::make_unique<SubtitleLayer>(eglWindow.getOutputTrc());
    }
    int outputWidth = 0, outputHeight = 0;
    getOutputSize(outputWidth, outputHeight);
    subtitleLayer->draw(subtitle, left, top, width, height, outputWidth, outputHeight);
}

bool GLESRender::drawAndSwap(int64_t presentTimeNS) {
    if (!window) {
        return true;
    }
    int width = 0, height = 0;
    getOutputSize(width, height);
    renderLogic->setScreenSize(width, height);
    renderLogic->setScaleType(scaleType);
    renderLogic->draw();
    drawSubtitle();
    return eglWindow.swapBuffer(presentTimeNS);
}

void GLESRender::releaseRenderLogic() {
    // 窗口可能会重建，字幕的GL资源也要一起释放
    subtitleLayer.reset();
    subtitle.reset();
    delete renderLogic;
    renderLogic = nullptr;
    renderFormat = AV_PIX_FMT_NONE;
    hasContent = false;
}

void GLESRender::release() {
    releaseRenderLogic();
    eglWindow.release();
    imageReader.reset();
}
