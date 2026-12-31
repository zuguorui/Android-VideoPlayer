//
// Created by zu on 2024/8/6.
//

#include "gl_utils.h"

#include <utility>

#include "util/utils.h"

using namespace std;

void create_vertex_objects(GLuint &VAO, GLuint &VBO, GLuint &EBO, float *vertexData, unsigned int *indices) {
    glGenVertexArrays(1, &VAO);
    glGenBuffers(1, &VBO);
    glGenBuffers(1, &EBO);

    glBindVertexArray(VAO);

    glBindBuffer(GL_ARRAY_BUFFER, VBO);

    glBufferData(GL_ARRAY_BUFFER, 20 * sizeof(float), vertexData, GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(0);

    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, 6 * sizeof(unsigned int), indices, GL_STATIC_DRAW);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}

bool compute_display_scale(int screenWidth, int screenHeight, int imageWidth, int imageHeight, int rotation, ScaleType scaleType, float &scaleX, float &scaleY) {
    if (screenWidth == 0 || screenHeight == 0 || imageWidth == 0 || imageHeight == 0) {
        return false;
    }

    // 如果是旋转90或者-90，交换图像宽高
    if (rotation % 180 != 0) {
        std::swap(imageWidth, imageHeight);
    }

    float frameW2H = imageWidth * 1.0f / imageHeight;
    float screenW2H = screenWidth * 1.0f / screenHeight;

    // FIT以较紧的一边为准，另一边留黑边；FULL以较松的一边为准，超出视图的部分会被裁掉
    scaleX = scaleY = 1;
    if (scaleType != ScaleType::FILL) {
        const bool fitWidth = (frameW2H >= screenW2H) == (scaleType == ScaleType::FIT);
        if (fitWidth) {
            scaleY = screenW2H / frameW2H;
        } else {
            scaleX = frameW2H / screenW2H;
        }
    }
    return true;
}

bool compute_vertex(int screenWidth, int screenHeight, int imageWidth, int imageHeight, int rotation, ScaleType scaleType, float *result) {
    float scaleX, scaleY;
    if (result == nullptr ||
        !compute_display_scale(screenWidth, screenHeight, imageWidth, imageHeight, rotation, scaleType, scaleX, scaleY)) {
        return false;
    }

    float screenLeft, screenRight, screenTop, screenBottom;
    float frameLeft, frameRight, frameTop, frameBottom;

    frameLeft = 0;
    frameRight = 1;
    frameTop = 1;
    frameBottom = 0;

    screenLeft = -scaleX;
    screenRight = scaleX;
    screenTop = scaleY;
    screenBottom = -scaleY;

    /*
     * 将frame坐标放到数组里进行旋转，也就是移动。
     * 注意GL的视图坐标和纹理坐标是上下颠倒的。
     * 坐标循序按视图顺时针：
     * 视图：l-t, r-t, r-b, l-b
     * 纹理：l-b, r-b, r-t, l-t
     *
     * 图像未旋转，不补偿。
     * 图像旋转-90度，需要旋转90度补偿：l-t, l-b, r-b, r-t，即纹理坐标顺时针循环移动1格。
     * 图像旋转90度，需要旋转-90度补偿：r-b, r-t, l-t, l-b，纹理坐标逆时针循环移动1格。
     * 图像旋转180度，需要旋转180度补偿：r-t, l-t, l-b, r-b，纹理坐标移动2格。
     * */
    // framePos存放纹理坐标，固定按l-b, r-b, r-t, l-t的顺序
    pair<float, float> framePos[] = {
            pair(frameLeft, frameBottom),
            pair(frameRight, frameBottom),
            pair(frameRight, frameTop),
            pair(frameLeft, frameTop),
            };

    // 补偿相反的角度
    int moveStep = -rotation / 90;

    cycle_move(framePos, 4, moveStep);

    float tmpVert[20] = {
            screenLeft, screenTop, 0, framePos[0].first, framePos[0].second,
            screenRight, screenTop, 0, framePos[1].first, framePos[1].second,
            screenRight, screenBottom, 0, framePos[2].first, framePos[2].second,
            screenLeft, screenBottom, 0, framePos[3].first, framePos[3].second,
    };

    memcpy(result, tmpVert, 20 * sizeof(float));

    return true;
}

void compute_yuv2rgb(AVColorSpace colorSpace, bool fullRange, int imageHeight, float *matrix, float *offset) {
    float kr, kb;
    switch (colorSpace) {
        case AVCOL_SPC_BT709:
            kr = 0.2126f, kb = 0.0722f;
            break;
        case AVCOL_SPC_BT470BG:
        case AVCOL_SPC_SMPTE170M:
        case AVCOL_SPC_FCC:
            kr = 0.299f, kb = 0.114f;
            break;
        case AVCOL_SPC_BT2020_NCL:
        case AVCOL_SPC_BT2020_CL:
            kr = 0.2627f, kb = 0.0593f;
            break;
        case AVCOL_SPC_SMPTE240M:
            kr = 0.212f, kb = 0.087f;
            break;
        default:
            if (imageHeight >= 720) {
                kr = 0.2126f, kb = 0.0722f;
            } else {
                kr = 0.299f, kb = 0.114f;
            }
            break;
    }
    const float kg = 1 - kr - kb;
    const float yScale = fullRange ? 1.0f : 255.0f / 219;
    const float cScale = fullRange ? 1.0f : 255.0f / 224;

    const float result[9] = {
            // y
            yScale, yScale, yScale,
            // u
            0, -2 * kb * (1 - kb) / kg * cScale, 2 * (1 - kb) * cScale,
            // v
            2 * (1 - kr) * cScale, -2 * kr * (1 - kr) / kg * cScale, 0,
    };
    memcpy(matrix, result, sizeof(result));
    offset[0] = fullRange ? 0.0f : 16.0f / 255;
    offset[1] = 128.0f / 255;
    offset[2] = 128.0f / 255;
}
