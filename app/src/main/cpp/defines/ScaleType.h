#pragma once

enum class ScaleType {
    FIT = 0,   // 保持比例，完整显示（可能有黑边）
    FULL = 1,  // 保持比例，铺满视图（可能裁切）
    FILL = 2,  // 拉伸铺满视图（可能变形）
};
