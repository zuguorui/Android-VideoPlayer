//
// Created by zu on 2024/8/6.
//

#pragma once

#include "IRenderLogic.h"
#include "platform/android/video_output/PlaneTexture.h"
#include "platform/android/video_output/RenderProgram.h"

/// NV12和NV21，区别只是U、V的先后顺序
class SemiPlanar_RenderLogic : public IRenderLogic {
public:
    explicit SemiPlanar_RenderLogic(bool isNV21);

    const char *name() override;

    bool isReady() override;

    bool update(const FrameWrapper *frame) override;

protected:
    void bindTextures() override;

private:
    const bool isNV21;

    PlaneTexture yPlane{1};
    PlaneTexture uvPlane{2};

    float yuv2rgb[9] = {};
    float yuvOffset[3] = {};

    RenderProgram renderProgram;
};
