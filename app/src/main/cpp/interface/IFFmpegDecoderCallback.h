#pragma once

class IFFmpegDecoderCallback {
public:
    virtual ~IFFmpegDecoderCallback() = default;
    /// 在seek线程回调
    virtual void onSeekStateChanged(bool isSeeking) = 0;
};
