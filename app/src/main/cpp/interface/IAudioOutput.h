//
// Created by 祖国瑞 on 2022/9/5.
//

#pragma once

#include <cstdint>
#include "model/AudioFormat.h"
#include "model/FrameWrapper.h"

struct AudioOutputCallback {
    void *userData = nullptr;
    /// 当前正在播放的音频时间戳。durationUS：时钟最多可以向后外推的时长
    void (*updatePtsUS)(void *userData, int64_t ptsUS, int64_t durationUS) = nullptr;
    /// 取下一帧，返回的对象归调用者所有。没有数据时返回空，此时应输出静音
    FrameWrapper *(*requireAudio)(void *userData) = nullptr;
};

/**
 * 音频输出。拉模式：打开并resume之后，由输出端在自己的线程里通过callback取数据。
 */
class IAudioOutput {
public:
    virtual ~IAudioOutput() = default;

    /// 只准备设备，调用resume后才开始取数据
    virtual bool open(const AudioFormat &format, const AudioOutputCallback &callback) = 0;
    /// 返回后保证不会再调用callback
    virtual void close() = 0;

    virtual void resume() = 0;
    virtual void pause() = 0;

    /// 丢弃已经取走但还没有播放的数据，seek时使用
    virtual void flush() = 0;
};
