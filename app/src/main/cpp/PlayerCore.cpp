#include "PlayerCore.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "base/FFmpegDecoder.h"
#include "interface/IAudioOutput.h"
#include "interface/IVideoOutput.h"
#include "platform/Log.h"
#include "platform/OutputFactory.h"
#include "util/TaskQueue.h"

#define TAG "PlayerCore"

using namespace std;

static constexpr int64_t PROGRESS_INTERVAL_MS = 200;

PlayerCore::PlayerCore() : sync(this) {
    av_log_set_callback(ffmpegLogCallback);
    taskQueue = new TaskQueue();
    decoder = new FFmpegDecoder();
    decoder->setAudioStreamCallback(this);
    decoder->setVideoStreamCallback(this);
    decoder->setDecoderCallback(this);
}

PlayerCore::~PlayerCore() {
    LOGD(TAG, "~PlayerCore");
    close();
    // 队列里可能还在处理播放完成，会用到decoder，要先停
    delete taskQueue;
    delete decoder;
}

// region settings

void PlayerCore::setSurface(void *newSurface) {
    lock_guard<mutex> lock(controlLock);
    surface = newSurface;
    if (videoOutput) {
        videoOutput->setSurface(newSurface);
    }
}

void PlayerCore::setScreenSize(int width, int height) {
    lock_guard<mutex> lock(controlLock);
    screenWidth = width;
    screenHeight = height;
    if (videoOutput) {
        videoOutput->setScreenSize(width, height);
    }
}

void PlayerCore::setVideoScaleType(ScaleType type) {
    lock_guard<mutex> lock(controlLock);
    videoScaleType = type;
    if (videoOutput) {
        videoOutput->setScaleType(type);
    }
}

void PlayerCore::setSubtitleFontConfig(const string &path) {
    lock_guard<mutex> lock(controlLock);
    subtitleRenderer.setFontConfig(path);
}

void PlayerCore::setPlayCallback(IPlayCallback *callback) {
    lock_guard<recursive_mutex> lock(callbackMutex);
    playCallback = callback;
}

// endregion

// region open & close

bool PlayerCore::open(const FileDesc &fileDesc) {
    lock_guard<mutex> lock(controlLock);
    closeLocked();

    bool success = decoder->open(fileDesc.path.c_str(), {});
    if (success) {
        dropTracksWithoutOutput();
        success = hasAudio || hasVideo;
    }
    if (!success) {
        LOGE(TAG, "open failed");
        closeLocked();
        notify([](IPlayCallback *cb) { cb->onOpenFailed(-1, "open failed"); });
        return false;
    }

    startSubtitleRenderer();
    opened = true;
    notify([](IPlayCallback *cb) { cb->onOpenSucceed(); });
    return true;
}

void PlayerCore::close() {
    lock_guard<mutex> lock(controlLock);
    closeLocked();
}

void PlayerCore::closeLocked() {
    const bool wasOpened = opened;
    const bool wasPlaying = decoder->isPlaying();
    generation++;

    // 顺序不能变：硬解帧释放时会访问解码器，所以必须先停掉渲染线程、释放所有取走的帧，最后才能关闭解码器。
    decoder->stop();
    closeAudioOutput();
    closeVideoOutput();
    // 内嵌字体的数据属于解码器，也要在它关闭之前停掉
    subtitleRenderer.stop();
    sync.reset();
    sync.setRunning(false);
    decoder->close();

    opened = false;
    hasAudio = false;
    hasVideo = false;
    completed = false;
    lastSeekUS = 0;
    lastProgressMS = -1;

    if (wasPlaying) {
        notify([](IPlayCallback *cb) { cb->onPlayStateChanged(false); });
    }
    if (wasOpened) {
        notify([](IPlayCallback *cb) { cb->onClosed(); });
    }
}

void PlayerCore::closeAudioOutput() {
    if (audioOutput) {
        audioOutput->close();
        delete audioOutput;
        audioOutput = nullptr;
    }
}

void PlayerCore::closeVideoOutput() {
    if (videoOutput) {
        videoOutput->close();
        delete videoOutput;
        videoOutput = nullptr;
    }
}

void PlayerCore::dropTracksWithoutOutput() {
    if (!audioOutput) {
        hasAudio = false;
        decoder->selectAudioStream(-1);
    }
    if (!videoOutput) {
        hasVideo = false;
        decoder->selectVideoStream(-1);
    }
}

void PlayerCore::startSubtitleRenderer() {
    SubtitleConfig config;
    if (!hasVideo || !decoder->getSubtitleConfig(config)) {
        return;
    }
    SubtitleRenderer::Callback callback;
    callback.userData = decoder;
    callback.requireSubtitle = [](void *userData) {
        return static_cast<FFmpegDecoder *>(userData)->requireSubtitle();
    };
    subtitleRenderer.start(config, callback);
}

// endregion

// region control

bool PlayerCore::play() {
    lock_guard<mutex> lock(controlLock);
    if (!opened) {
        LOGE(TAG, "play: not opened");
        return false;
    }
    if (completed) {
        // 播放完成后再次播放，从头开始
        decoder->seek(0);
    }
    sync.setRunning(true);
    decoder->play();
    resumeOutputs();
    notify([](IPlayCallback *cb) { cb->onPlayStateChanged(true); });
    return true;
}

void PlayerCore::pause() {
    lock_guard<mutex> lock(controlLock);
    if (!opened) {
        return;
    }
    pauseLocked();
    notify([](IPlayCallback *cb) { cb->onPlayStateChanged(false); });
}

void PlayerCore::resumeOutputs() {
    if (audioOutput) {
        audioOutput->resume();
    }
    if (videoOutput) {
        videoOutput->resume();
    }
}

void PlayerCore::pauseLocked() {
    decoder->pause();
    if (audioOutput) {
        audioOutput->pause();
    }
    if (videoOutput) {
        videoOutput->pause();
    }
    sync.setRunning(false);
}

void PlayerCore::seek(int64_t ptsUS) {
    lock_guard<mutex> lock(controlLock);
    if (!opened) {
        return;
    }
    lastSeekUS = ptsUS;
    decoder->seek(ptsUS);
}

bool PlayerCore::isPlaying() {
    return decoder->isPlaying();
}

int64_t PlayerCore::getDurationUS() {
    lock_guard<mutex> lock(controlLock);
    return decoder->getDurationUS();
}

int64_t PlayerCore::getPositionUS() {
    int64_t pts;
    return sync.getMediaClock(pts) ? max<int64_t>(pts, 0) : lastSeekUS.load();
}

// endregion

// region streams

vector<AudioStreamInfo> PlayerCore::getAudioStreamsInfo() {
    lock_guard<mutex> lock(controlLock);
    return decoder->getAudioStreamsInfo();
}

vector<VideoStreamInfo> PlayerCore::getVideoStreamsInfo() {
    lock_guard<mutex> lock(controlLock);
    return decoder->getVideoStreamsInfo();
}

vector<SubtitleStreamInfo> PlayerCore::getSubtitleStreamsInfo() {
    lock_guard<mutex> lock(controlLock);
    return decoder->getSubtitleStreamsInfo();
}

int PlayerCore::getCurrentSubtitleStreamIndex() {
    lock_guard<mutex> lock(controlLock);
    return decoder->getCurrentSubtitleStreamIndex();
}

int PlayerCore::getCurrentVideoStreamIndex() {
    lock_guard<mutex> lock(controlLock);
    return decoder->getCurrentVideoStreamIndex();
}

int PlayerCore::getCurrentAudioStreamIndex() {
    lock_guard<mutex> lock(controlLock);
    return decoder->getCurrentAudioStreamIndex();
}

bool PlayerCore::switchAudioStreamLocked(int streamIndex) {
    closeAudioOutput();
    hasAudio = false;
    // 成功时会在onFormatChanged里打开audioOutput
    return decoder->selectAudioStream(streamIndex) && audioOutput;
}

bool PlayerCore::selectAudioStream(int streamIndex) {
    lock_guard<mutex> lock(controlLock);
    if (!opened) {
        return false;
    }
    const int previous = decoder->getCurrentAudioStreamIndex();
    if (streamIndex == previous) {
        return true;
    }
    // seek线程会用到audioOutput和videoOutput，等它结束才能更换
    decoder->waitSeekFinished();
    const int64_t position = getPositionUS();

    const vector<AudioStreamInfo> streams = decoder->getAudioStreamsInfo();
    const bool exists = any_of(streams.begin(), streams.end(), [=](const AudioStreamInfo &info) {
        return info.streamIndex == streamIndex;
    });
    // 序号不存在就是要关闭音频，没有输出也算成功
    const bool success = switchAudioStreamLocked(streamIndex) || !exists;
    if (!success) {
        LOGE(TAG, "select audio stream %d failed, restore %d", streamIndex, previous);
        switchAudioStreamLocked(previous);
    }
    LOGI(TAG, "current audio stream = %d, position = %.3f s", decoder->getCurrentAudioStreamIndex(),
         position / 1000000.0);
    refreshAfterSelect(position);
    if (success) {
        notify([=](IPlayCallback *cb) { cb->onStreamChanged(streamIndex); });
    }
    return success;
}

bool PlayerCore::selectVideoStream(int streamIndex) {
    lock_guard<mutex> lock(controlLock);
    if (!opened) {
        return false;
    }
    if (streamIndex == decoder->getCurrentVideoStreamIndex()) {
        return true;
    }
    decoder->waitSeekFinished();
    const int64_t position = getPositionUS();
    closeVideoOutput();
    hasVideo = false;
    // 释放手里的硬解帧，之后decoder会关闭旧的解码器
    sync.reset();
    bool success = decoder->selectVideoStream(streamIndex);
    refreshAfterSelect(position);
    if (success) {
        notify([=](IPlayCallback *cb) { cb->onStreamChanged(streamIndex); });
    }
    return success;
}

bool PlayerCore::selectSubtitleStream(int streamIndex) {
    lock_guard<mutex> lock(controlLock);
    if (!opened) {
        return false;
    }
    const int previous = decoder->getCurrentSubtitleStreamIndex();
    if (streamIndex == previous) {
        return true;
    }
    decoder->waitSeekFinished();
    const int64_t position = getPositionUS();
    subtitleRenderer.stop();
    const bool success = decoder->selectSubtitleStream(streamIndex);
    if (!success) {
        LOGE(TAG, "select subtitle stream %d failed, restore %d", streamIndex, previous);
        decoder->selectSubtitleStream(previous);
    }
    LOGI(TAG, "current subtitle stream = %d", decoder->getCurrentSubtitleStreamIndex());
    if (decoder->getCurrentSubtitleStreamIndex() >= 0) {
        startSubtitleRenderer();
        refreshAfterSelect(position);
    } else if (videoOutput) {
        // 关闭字幕不需要重新读取数据，只要把画面上的字幕去掉
        videoOutput->redraw();
    }
    if (success) {
        notify([=](IPlayCallback *cb) { cb->onStreamChanged(streamIndex); });
    }
    return success;
}

void PlayerCore::refreshAfterSelect(int64_t position) {
    lastSeekUS = position;
    dropTracksWithoutOutput();
    if (!hasAudio && !hasVideo) {
        return;
    }
    // 新轨道的数据要从当前位置重新读取，否则要等到读取位置之后才有声音或画面。
    // 用精确seek，否则画面会退回到前一个关键帧。
    // 先seek再恢复输出，seek期间输出端取不到帧，不会漏出读取位置之后的声音。
    decoder->seek(position, true);
    if (decoder->isPlaying()) {
        resumeOutputs();
    }
}

void PlayerCore::onFormatChanged(const AudioFormat *format) {
    LOGI(TAG, "audio format: sampleRate = %d, channels = %d, format = %s", format->sampleRate,
         format->channelLayout.nb_channels, av_get_sample_fmt_name(format->sampleFormat));
    closeAudioOutput();
    audioOutput = createAudioOutput();
    if (!audioOutput) {
        return;
    }
    AudioOutputCallback callback;
    callback.userData = &sync;
    callback.requireAudio = SyncEngine::requireAudio;
    callback.updatePtsUS = SyncEngine::updateAudioPts;
    hasAudio = true;
    if (!audioOutput->open(*format, callback)) {
        LOGE(TAG, "open audio output failed");
        closeAudioOutput();
        hasAudio = false;
    }
}

AVBufferRef *PlayerCore::onPrepareHWDevice(const AVCodecParameters *params) {
    closeVideoOutput();
    videoOutput = createVideoOutput(surface);
    if (!videoOutput) {
        LOGW(TAG, "no video output, surface = %p", surface);
        return nullptr;
    }
    return videoOutput->prepareHWDevice(params);
}

void PlayerCore::onFormatChanged(const VideoFormat *format) {
    LOGI(TAG, "video format: %dx%d, %s, hw = %d, bitDepth = %d, colorSpace = %d, trc = %d, hdr = %d, rotate = %d",
         format->width, format->height, av_get_pix_fmt_name(format->pixelFormat), format->isHardware(),
         format->bitDepth, format->colorSpace, format->colorTrc, format->isHDR, format->rotate);
    if (!videoOutput) {
        return;
    }
    const bool swapped = format->rotate % 180 != 0;
    subtitleRenderer.setVideoSize(swapped ? format->height : format->width, swapped ? format->width : format->height);
    videoOutput->setScaleType(videoScaleType);
    videoOutput->setScreenSize(screenWidth, screenHeight);

    VideoOutputCallback callback;
    callback.userData = &sync;
    callback.requireVideo = SyncEngine::requireVideo;
    callback.updatePtsUS = SyncEngine::updateVideoPts;
    callback.requireSubtitle = SyncEngine::requireSubtitle;
    hasVideo = true;
    if (!videoOutput->open(*format, callback)) {
        LOGE(TAG, "open video output failed");
        closeVideoOutput();
        hasVideo = false;
    }
}

// endregion

// region callback

void PlayerCore::notify(function<void(IPlayCallback *)> &&action) {
    taskQueue->post([this, action = std::move(action)] {
        lock_guard<recursive_mutex> lock(callbackMutex);
        if (playCallback) {
            action(playCallback);
        }
    });
}

void PlayerCore::onSeekStateChanged(bool isSeeking) {
    // 在seek线程，不能获取controlLock
    if (isSeeking) {
        generation++;
        // 先让输出端丢掉旧数据，再清时钟，否则旧帧的时间戳会污染新的时钟
        if (audioOutput) {
            audioOutput->flush();
        }
        if (videoOutput) {
            videoOutput->flush();
        }
        subtitleRenderer.flush(decoder->getSubtitleSerial());
        sync.reset();
        completed = false;
        lastProgressMS = -1;
    }
    notify([=](IPlayCallback *cb) { cb->onSeekStateChanged(isSeeking); });
}

void PlayerCore::maybeReportProgress() {
    int64_t pts;
    if (decoder->isSeeking() || !sync.getMediaClock(pts)) {
        return;
    }
    const int64_t positionMS = max<int64_t>(pts, 0) / 1000;
    const int64_t last = lastProgressMS;
    if (last >= 0 && llabs(positionMS - last) < PROGRESS_INTERVAL_MS) {
        return;
    }
    lastProgressMS = positionMS;
    notify([=](IPlayCallback *cb) { cb->onProgressChanged(positionMS); });
}

void PlayerCore::checkCompleted() {
    // 在音频线程或渲染线程，不能获取controlLock
    if ((hasAudio && !sync.isAudioEOS()) || (hasVideo && !sync.isVideoEOS())) {
        return;
    }
    if (completed.exchange(true)) {
        return;
    }
    taskQueue->post([this, gen = generation.load()] { handleCompleted(gen); });
}

void PlayerCore::handleCompleted(int gen) {
    {
        lock_guard<mutex> lock(controlLock);
        if (!opened || gen != generation) {
            return;
        }
        // 先停下来再通知。上层收到后可能会seek到开头，如果仍处于播放状态就会自动重播
        pauseLocked();
    }
    LOGI(TAG, "play completed");
    notify([](IPlayCallback *cb) { cb->onCompleted(); });
}

// endregion
