#pragma once

#include <string>

struct SubtitleStreamInfo {
    int streamIndex = -1;
    std::string language;
    std::string title;
    std::string codecName;
};
