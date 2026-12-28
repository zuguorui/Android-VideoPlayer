//
// Created by 祖国瑞 on 2022/9/27.
//

#pragma once

#include <memory>

#include "interface/IAudioOutput.h"

/**
 * 基于oboe的音频输出，统一以交错的float送给设备。
 *
 * 音频是播放的主时钟，所以设备断开（例如拔出耳机）时会自动重新打开，否则视频也会停住。
 */
class OboePlayer : public IAudioOutput {
public:
    OboePlayer() = default;
    ~OboePlayer() override;

    bool open(const AudioFormat &format, const AudioOutputCallback &callback) override;

    void close() override;

    void resume() override;

    void pause() override;

    void flush() override;

private:
    /// oboe会在自己的线程里访问它，所以用shared_ptr单独管理生命周期
    class Stream;
    std::shared_ptr<Stream> stream;
};
