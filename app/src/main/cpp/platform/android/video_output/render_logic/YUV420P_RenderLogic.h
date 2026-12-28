//
// Created by zu on 2024/8/6.
//

#pragma once

#include "IRenderLogic.h"
#include "platform/android/video_output/PlaneTexture.h"
#include "platform/android/video_output/RenderProgram.h"

class YUV420P_RenderLogic : public IRenderLogic {
public:
    YUV420P_RenderLogic();

    const char *name() override;

    bool isReady() override;

    bool update(const FrameWrapper *frame) override;

protected:
    void bindTextures() override;

private:
    PlaneTexture yPlane{1};
    PlaneTexture uPlane{1};
    PlaneTexture vPlane{1};

    float yuv2rgb[9] = {};
    float yuvOffset[3] = {};

    RenderProgram renderProgram;
};
