//
// Created by zu on 2024/8/6.
//

#include "SemiPlanar_RenderLogic.h"
#include "platform/Log.h"
#include "platform/android/video_output/ShaderScripts.h"

#define TAG "SemiPlanar_RenderLogic"

SemiPlanar_RenderLogic::SemiPlanar_RenderLogic(bool isNV21) : isNV21(isNV21) {
    if (!renderProgram.compile(texture_vert_code, render_semi_planar_frag_code)) {
        LOGE(TAG, "compile program failed");
    }
}

const char *SemiPlanar_RenderLogic::name() {
    return isNV21 ? "NV21_RenderLogic" : "NV12_RenderLogic";
}

bool SemiPlanar_RenderLogic::isReady() {
    return renderProgram.isReady();
}

bool SemiPlanar_RenderLogic::update(const FrameWrapper *frame) {
    const AVFrame *avFrame = frame->frame();
    compute_yuv2rgb(avFrame->colorspace, avFrame->color_range == AVCOL_RANGE_JPEG, avFrame->height, yuv2rgb, yuvOffset);
    return yPlane.upload(avFrame->data[0], avFrame->linesize[0], avFrame->width, avFrame->height) &&
           uvPlane.upload(avFrame->data[1], avFrame->linesize[1], (avFrame->width + 1) / 2, (avFrame->height + 1) / 2);
}

void SemiPlanar_RenderLogic::bindTextures() {
    renderProgram.use();
    yPlane.bind(0);
    uvPlane.bind(1);
    renderProgram.setInt("y_tex", 0);
    renderProgram.setInt("uv_tex", 1);
    renderProgram.setBool("swap_uv", isNV21);
    renderProgram.setMat3("yuv2rgb", yuv2rgb);
    renderProgram.setVec3("yuv_offset", yuvOffset);
}
