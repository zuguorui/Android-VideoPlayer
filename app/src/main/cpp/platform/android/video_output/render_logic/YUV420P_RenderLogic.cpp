//
// Created by zu on 2024/8/6.
//

#include "YUV420P_RenderLogic.h"
#include "platform/Log.h"
#include "platform/android/video_output/ShaderScripts.h"

#define TAG "YUV420P_RenderLogic"

YUV420P_RenderLogic::YUV420P_RenderLogic() {
    if (!renderProgram.compile(texture_vert_code, render_yuv420p_frag_code)) {
        LOGE(TAG, "compile program failed");
    }
}

const char *YUV420P_RenderLogic::name() {
    return "YUV420P_RenderLogic";
}

bool YUV420P_RenderLogic::isReady() {
    return renderProgram.isReady();
}

bool YUV420P_RenderLogic::update(const FrameWrapper *frame) {
    const AVFrame *avFrame = frame->frame();
    const bool fullRange = avFrame->color_range == AVCOL_RANGE_JPEG || avFrame->format == AV_PIX_FMT_YUVJ420P;
    compute_yuv2rgb(avFrame->colorspace, fullRange, avFrame->height, yuv2rgb, yuvOffset);

    // 宽高为奇数时，色度平面向上取整
    const int chromaWidth = (avFrame->width + 1) / 2;
    const int chromaHeight = (avFrame->height + 1) / 2;
    return yPlane.upload(avFrame->data[0], avFrame->linesize[0], avFrame->width, avFrame->height) &&
           uPlane.upload(avFrame->data[1], avFrame->linesize[1], chromaWidth, chromaHeight) &&
           vPlane.upload(avFrame->data[2], avFrame->linesize[2], chromaWidth, chromaHeight);
}

void YUV420P_RenderLogic::bindTextures() {
    renderProgram.use();
    yPlane.bind(0);
    uPlane.bind(1);
    vPlane.bind(2);
    renderProgram.setInt("y_tex", 0);
    renderProgram.setInt("u_tex", 1);
    renderProgram.setInt("v_tex", 2);
    renderProgram.setMat3("yuv2rgb", yuv2rgb);
    renderProgram.setVec3("yuv_offset", yuvOffset);
}
