#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

enum class SubtitleType {
    /// 自带样式的ASS、SSA
    ASS,
    /// SRT等纯文本字幕。FFmpeg解码后也是ASS格式，但样式由我们决定
    TEXT,
    /// PGS等图像字幕
    BITMAP,
};

/// 文件里内嵌的字体，数据属于FFmpegDecoder，在它关闭之前有效
struct SubtitleFont {
    std::string name;
    const uint8_t *data = nullptr;
    size_t size = 0;
};

/// 渲染一条字幕轨需要的信息
struct SubtitleConfig {
    SubtitleType type = SubtitleType::TEXT;
    /// ASS的文件头，包含样式。图像字幕为空
    std::string header;
    std::vector<SubtitleFont> fonts;
};
