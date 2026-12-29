#pragma once

#include <memory>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <media/NdkImage.h>

#include "IRenderLogic.h"
#include "platform/android/video_output/HWImageReader.h"
#include "platform/android/video_output/RenderProgram.h"

/**
 * 渲染MediaCodec硬解的帧（AV_PIX_FMT_MEDIACODEC），零拷贝。流程见HWImageReader。
 */
class OES_RenderLogic : public IRenderLogic {
public:
    /// hlgToPq: 视频是HLG，但窗口是PQ时，需要在着色器里转换
    OES_RenderLogic(std::shared_ptr<HWImageReader> reader, bool hlgToPq);
    ~OES_RenderLogic() override;

    const char *name() override;

    bool isReady() override;

    bool update(const FrameWrapper *frame) override;

protected:
    void bindTextures() override;

private:
    struct HWImage {
        AImage *image = nullptr;
        EGLImageKHR eglImage = EGL_NO_IMAGE_KHR;
    };

    std::shared_ptr<HWImageReader> reader;
    const bool hlgToPq;

    /// 正在显示的图像
    HWImage current;
    /// 上一张图像。GPU可能还在读取它，所以晚一帧再还给解码器
    HWImage previous;

    float crop[4] = {0, 0, 1, 1};

    GLuint texture = 0;
    RenderProgram renderProgram;

    void releaseImage(HWImage &image);
    void updateCrop(const AImage *image, const AHardwareBuffer *buffer);
};
