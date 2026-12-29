//
// Created by 祖国瑞 on 2022/9/27.
//

#include "OboePlayer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

#include "oboe/Oboe.h"
#include "platform/Log.h"
#include "util/AudioConverter.h"
#include "util/sample_loader.h"

#define TAG "OboePlayer"

using namespace std;

/// 每隔多少次回调查询一次输出延迟
static constexpr int LATENCY_QUERY_INTERVAL = 32;
/// 延迟变化小于这个值时忽略，避免时钟抖动
static constexpr int64_t LATENCY_TOLERANCE_US = 10 * 1000;
static constexpr int64_t MAX_LATENCY_US = 1000 * 1000;

class OboePlayer::Stream : public oboe::AudioStreamDataCallback,
                           public oboe::AudioStreamErrorCallback,
                           public enable_shared_from_this<OboePlayer::Stream> {
public:
    ~Stream() override {
        av_channel_layout_uninit(&srcLayout);
        av_channel_layout_uninit(&dstLayout);
        av_channel_layout_uninit(&converterLayout);
    }

    bool open(const AudioFormat &format, const AudioOutputCallback &cb) {
        lock_guard<mutex> lock(streamMutex);
        callback = cb;
        srcSampleRate = format.sampleRate;
        av_channel_layout_copy(&srcLayout, &format.channelLayout);
        return openStreamLocked();
    }

    void close() {
        {
            // 拿到锁之后，回调不会再使用callback
            lock_guard<mutex> lock(dataMutex);
            closed = true;
            dropFrameLocked();
        }
        lock_guard<mutex> lock(streamMutex);
        if (audioStream) {
            audioStream->stop();
            audioStream->close();
            audioStream.reset();
        }
    }

    void setRunning(bool run) {
        lock_guard<mutex> lock(streamMutex);
        running = run;
        if (audioStream) {
            oboe::Result result = run ? audioStream->requestStart() : audioStream->requestPause();
            if (result != oboe::Result::OK) {
                LOGW(TAG, "set running %d failed, result = %s", run, oboe::convertToText(result));
            }
        }
    }

    void flush() {
        {
            lock_guard<mutex> lock(dataMutex);
            dropFrameLocked();
        }
        lock_guard<mutex> lock(streamMutex);
        // 设备缓存里的旧数据只有在暂停状态下才能清除
        if (audioStream && audioStream->getState() == oboe::StreamState::Paused) {
            audioStream->requestFlush();
        }
    }

    oboe::DataCallbackResult onAudioReady(oboe::AudioStream *oboeStream, void *audioData, int32_t numFrames) override {
        auto *out = (float *) audioData;
        const int channels = oboeStream->getChannelCount();
        const int sampleRate = oboeStream->getSampleRate();
        updateLatency(oboeStream);

        lock_guard<mutex> lock(dataMutex);
        int filled = 0;
        while (!closed && filled < numFrames) {
            if (offset >= sampleCount && !nextFrameLocked(sampleRate)) {
                break;
            }
            if (filled == 0) {
                // 写入的数据要经过latency之后才能听到，时钟要以听到的为准
                const int64_t ptsUS = framePtsUS + (int64_t) offset * 1000000 / sampleRate - latencyUS;
                // 回调间隔可能不均匀，允许时钟多走一个周期
                const int64_t durationUS = (int64_t) numFrames * 1000000 / sampleRate;
                callback.updatePtsUS(callback.userData, ptsUS, durationUS * 2);
            }
            const int count = min(numFrames - filled, sampleCount - offset);
            memcpy(out + (size_t) filled * channels, pcm + (size_t) offset * channels, sizeof(float) * count * channels);
            filled += count;
            offset += count;
        }
        if (filled < numFrames) {
            memset(out + (size_t) filled * channels, 0, sizeof(float) * (numFrames - filled) * channels);
        }
        return closed ? oboe::DataCallbackResult::Stop : oboe::DataCallbackResult::Continue;
    }

    void onErrorAfterClose(oboe::AudioStream *oboeStream, oboe::Result error) override {
        LOGW(TAG, "stream error: %s, reopen", oboe::convertToText(error));
        lock_guard<mutex> lock(streamMutex);
        if (closed || audioStream.get() != oboeStream) {
            return;
        }
        audioStream.reset();
        if (openStreamLocked() && running) {
            audioStream->requestStart();
        }
    }

private:
    /// 保护设备流的打开、关闭和启停。音频回调不能获取它
    mutex streamMutex;
    shared_ptr<oboe::AudioStream> audioStream;
    bool running = false;
    int srcSampleRate = 0;
    AVChannelLayout srcLayout = {};

    /// 保护以下与数据相关的成员
    mutex dataMutex;
    atomic_bool closed{false};
    AudioOutputCallback callback;
    AVChannelLayout dstLayout = {};
    AVSampleFormat dstFormat = AV_SAMPLE_FMT_FLT;

    /// 当前帧，pcm指向它（不需要转换时）或者pcmBuffer
    FrameWrapper *frame = nullptr;
    const float *pcm = nullptr;
    vector<float> pcmBuffer;
    int sampleCount = 0;
    int offset = 0;
    int64_t framePtsUS = 0;

    AudioConverter converter;
    /// converter当前的输入格式，变化时要重建
    AVChannelLayout converterLayout = {};
    int converterSampleRate = 0;
    int converterFormat = AV_SAMPLE_FMT_NONE;

    // 只在回调线程访问
    int latencyCountdown = 0;
    int64_t latencyUS = 0;

    bool openStreamLocked() {
        // 多声道一律下混为立体声。不能按源的声道数打开：即使设备只有两个声道也会成功，
        // 但系统不知道每个声道的含义，只会播放前两个，中置声道里的人声就丢了
        if (!tryOpenLocked(min(srcLayout.nb_channels, 2)) && !tryOpenLocked(2)) {
            return false;
        }
        const int channels = audioStream->getChannelCount();
        LOGI(TAG, "open stream: %d Hz, %d channels, api = %s", audioStream->getSampleRate(), channels,
             oboe::convertToText(audioStream->getAudioApi()));

        lock_guard<mutex> lock(dataMutex);
        dropFrameLocked();
        // 重新打开后设备的参数可能不同
        converter.reset();
        converterFormat = AV_SAMPLE_FMT_NONE;
        av_channel_layout_uninit(&dstLayout);
        if (channels == srcLayout.nb_channels) {
            av_channel_layout_copy(&dstLayout, &srcLayout);
        } else {
            av_channel_layout_default(&dstLayout, channels);
        }
        return true;
    }

    bool tryOpenLocked(int channels) {
        oboe::AudioStreamBuilder builder;
        builder.setDirection(oboe::Direction::Output)
                ->setFormat(oboe::AudioFormat::Float)
                ->setChannelCount(channels)
                ->setSampleRate(srcSampleRate)
                ->setUsage(oboe::Usage::Media)
                ->setContentType(oboe::ContentType::Movie)
                ->setDataCallback(static_pointer_cast<oboe::AudioStreamDataCallback>(shared_from_this()))
                ->setErrorCallback(static_pointer_cast<oboe::AudioStreamErrorCallback>(shared_from_this()));
        oboe::Result result = builder.openStream(audioStream);
        if (result != oboe::Result::OK) {
            LOGE(TAG, "open stream with %d channels failed, result = %s", channels, oboe::convertToText(result));
            audioStream.reset();
            return false;
        }
        if (audioStream->getFormat() != oboe::AudioFormat::Float) {
            LOGE(TAG, "float format is not supported");
            audioStream->close();
            audioStream.reset();
            return false;
        }
        return true;
    }

    void dropFrameLocked() {
        delete frame;
        frame = nullptr;
        pcm = nullptr;
        sampleCount = 0;
        offset = 0;
    }

    bool nextFrameLocked(int sampleRate) {
        dropFrameLocked();
        frame = callback.requireAudio(callback.userData);
        if (!frame) {
            return false;
        }
        framePtsUS = frame->pts();
        if (!convertFrameLocked(sampleRate)) {
            // 丢掉这一帧，下次再取
            dropFrameLocked();
            return false;
        }
        return true;
    }

    /// 根据格式选择开销最小的方式：直接使用、交错排列、完整转换
    bool convertFrameLocked(int sampleRate) {
        const AVFrame *avFrame = frame->frame();
        const int channels = dstLayout.nb_channels;
        const bool sameSpec = avFrame->sample_rate == sampleRate && avFrame->ch_layout.nb_channels == channels;

        if (sameSpec && avFrame->format == AV_SAMPLE_FMT_FLT) {
            pcm = (const float *) frame->data()[0];
            sampleCount = avFrame->nb_samples;
            return true;
        }

        if (sameSpec && avFrame->format == AV_SAMPLE_FMT_FLTP) {
            reserveBuffer((size_t) avFrame->nb_samples * channels);
            merge_channels((uint8_t **) frame->data(), 0, (uint8_t *) pcmBuffer.data(), sizeof(float), channels,
                           avFrame->nb_samples);
            pcm = pcmBuffer.data();
            sampleCount = avFrame->nb_samples;
            return true;
        }

        if (!prepareConverterLocked(avFrame, sampleRate)) {
            return false;
        }
        const int capacity = converter.getMaxOutputSamples(avFrame->nb_samples);
        reserveBuffer((size_t) max(capacity, 0) * channels);
        uint8_t *output = (uint8_t *) pcmBuffer.data();
        const int converted = converter.convert(frame->data(), avFrame->nb_samples, &output, capacity);
        if (converted <= 0) {
            return false;
        }
        pcm = pcmBuffer.data();
        sampleCount = converted;
        return true;
    }

    bool prepareConverterLocked(const AVFrame *avFrame, int sampleRate) {
        if (converterFormat == avFrame->format && converterSampleRate == avFrame->sample_rate &&
            av_channel_layout_compare(&converterLayout, &avFrame->ch_layout) == 0) {
            return true;
        }
        converterFormat = AV_SAMPLE_FMT_NONE;
        if (!converter.setFormat(avFrame->sample_rate, avFrame->ch_layout, (AVSampleFormat) avFrame->format,
                                 sampleRate, dstLayout, dstFormat)) {
            return false;
        }
        converterFormat = avFrame->format;
        converterSampleRate = avFrame->sample_rate;
        av_channel_layout_copy(&converterLayout, &avFrame->ch_layout);
        return true;
    }

    void reserveBuffer(size_t size) {
        if (pcmBuffer.size() < size) {
            pcmBuffer.resize(size);
        }
    }

    void updateLatency(oboe::AudioStream *oboeStream) {
        if (latencyCountdown-- > 0) {
            return;
        }
        latencyCountdown = LATENCY_QUERY_INTERVAL;
        auto result = oboeStream->calculateLatencyMillis();
        int64_t latency;
        if (result) {
            latency = (int64_t) (result.value() * 1000);
        } else if (latencyUS == 0) {
            // 刚启动时还查不到，先用缓存大小估计，并尽快重试
            latency = (int64_t) oboeStream->getBufferSizeInFrames() * 1000000 / oboeStream->getSampleRate();
            latencyCountdown = 2;
        } else {
            latencyCountdown = 2;
            return;
        }
        latency = clamp<int64_t>(latency, 0, MAX_LATENCY_US);
        if (llabs(latency - latencyUS) > LATENCY_TOLERANCE_US) {
            LOGD(TAG, "latency = %.1f ms", latency / 1000.0);
            latencyUS = latency;
        }
    }
};

OboePlayer::~OboePlayer() {
    close();
}

bool OboePlayer::open(const AudioFormat &format, const AudioOutputCallback &callback) {
    close();
    stream = make_shared<Stream>();
    if (!stream->open(format, callback)) {
        close();
        return false;
    }
    return true;
}

void OboePlayer::close() {
    if (stream) {
        stream->close();
        stream.reset();
    }
}

void OboePlayer::resume() {
    if (stream) {
        stream->setRunning(true);
    }
}

void OboePlayer::pause() {
    if (stream) {
        stream->setRunning(false);
    }
}

void OboePlayer::flush() {
    if (stream) {
        stream->flush();
    }
}
