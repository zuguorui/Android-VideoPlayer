//
// Created by zu on 2024/8/6.
//

#pragma once

#include <GLES3/gl3.h>

#include "defines/ScaleType.h"

extern "C" {
#include "FFmpeg/libavutil/pixfmt.h"
}

void create_vertex_objects(GLuint &VAO, GLuint &VBO, GLuint &EBO, float *vertexData, unsigned int *indices);

/// 视频画面在屏幕上的显示范围，相对屏幕宽高的比例。大于1表示超出屏幕，会被裁掉
bool compute_display_scale(int screenWidth, int screenHeight, int imageWidth, int imageHeight, int rotation, ScaleType scaleType, float &scaleX, float &scaleY);

bool compute_vertex(int screenWidth, int screenHeight, int imageWidth, int imageHeight, int rotation, ScaleType scaleType, float *result);

/**
 * 计算YUV转RGB的参数：rgb = matrix * (yuv - offset)，yuv取值0~1。
 * 色彩空间未知时按分辨率推断：高清为BT.709，标清为BT.601。
 * @param matrix 3x3，列主序
 */
void compute_yuv2rgb(AVColorSpace colorSpace, bool fullRange, int imageHeight, float *matrix, float *offset);
