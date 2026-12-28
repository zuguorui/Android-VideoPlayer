#pragma once

extern "C" {
#include "FFmpeg/libavutil/rational.h"
}

static const AVRational TIME_BASE_MILL_SECOND{1, 1000};
static const AVRational TIME_BASE_MICRO_SECOND{1, 1000000};
