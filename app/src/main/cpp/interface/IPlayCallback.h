#pragma once

#include <cstdint>

/// 播放器对上层的回调。都在PlayerCore内部的消息线程里调用。
class IPlayCallback {
public:
    virtual ~IPlayCallback() = default;

    virtual void onOpenFailed(int code, const char *message) = 0;
    virtual void onOpenSucceed() = 0;
    virtual void onProgressChanged(int64_t positionMS) = 0;
    virtual void onPlayStateChanged(bool playing) = 0;
    virtual void onSeekStateChanged(bool seeking) = 0;
    virtual void onStreamChanged(int streamIndex) = 0;
    virtual void onClosed() = 0;
    virtual void onCompleted() = 0;
};
