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

bool compute_vertex(int screenWidth, int screenHeight, int imageWidth, int imageHeight, int rotation, ScaleType scaleType, float *result);

/**
 * 计算YUV转RGB的参数：rgb = matrix * (yuv - offset)，yuv取值0~1。
 * 色彩空间未知时按分辨率推断：高清为BT.709，标清为BT.601。
 * @param matrix 3x3，列主序
 */
void compute_yuv2rgb(AVColorSpace colorSpace, bool fullRange, int imageHeight, float *matrix, float *offset);
