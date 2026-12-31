#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

/// 图像字幕里的一块。保留调色板格式，占用的内存只有RGBA的四分之一
struct SubtitleBitmap {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    std::vector<uint8_t> indices;
    /// 0xAARRGGBB
    std::array<uint32_t, 256> palette = {};
};

/// 解码后的一条字幕，时间单位是微秒
struct SubtitleFrame {
    /// 没有明确的结束时间，显示到下一条为止
    static constexpr int64_t UNKNOWN_DURATION = -1;

    int64_t ptsUS = 0;
    int64_t durationUS = UNKNOWN_DURATION;
    /// 每次seek后递增，用来识别seek之前的数据
    int serial = 0;

    /// ASS事件，格式和MKV里的一样：ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text
    std::vector<std::string> events;

    /// 图像字幕。两者都为空时，表示清除之前的图像
    std::vector<SubtitleBitmap> bitmaps;
    /// 图像坐标所在的画布大小，未知时为0
    int canvasWidth = 0;
    int canvasHeight = 0;
};
