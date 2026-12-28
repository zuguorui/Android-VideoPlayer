#pragma once

#include "model/AudioFormat.h"

class IAudioStreamCallback {
public:
    virtual ~IAudioStreamCallback() = default;
    virtual void onFormatChanged(const AudioFormat *format) = 0;
};
