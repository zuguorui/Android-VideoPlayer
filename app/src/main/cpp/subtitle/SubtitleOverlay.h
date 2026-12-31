#pragma once

#include <cstdint>
#include <vector>

/**
 * 某一时刻的字幕画面。所有图块拼在一张图集里，按顺序绘制各个矩形。生成之后不再修改。
 */
struct SubtitleOverlay {
    struct Quad {
        /// 在画布上的位置。图像字幕可能超出画布，例如画面裁掉黑边之后，字幕仍然在黑边里
        float left, top, right, bottom;
        /// 在图集里的位置，单位为像素
        int atlasX, atlasY, atlasWidth, atlasHeight;
        /// r, g, b, a，只用于单通道的图集
        uint8_t color[4];
    };

    /// 排版时使用的画布大小，对应视频画面的显示区域
    int canvasWidth = 0;
    int canvasHeight = 0;

    /// 1：只有透明度，颜色在Quad里。4：预乘的RGBA
    int channels = 1;
    int atlasWidth = 0;
    int atlasHeight = 0;
    std::vector<uint8_t> atlas;
    std::vector<Quad> quads;
};
