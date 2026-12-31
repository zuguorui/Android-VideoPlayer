#include "PlayerCore.h"

#include <algorithm>
#include <cmath>

#include "base/FFmpegDecoder.h"
#include "platform/Log.h"
#include "util/utils.h"

#define TAG "SyncEngine"

using namespace std;

/// 视频落后时钟超过这个值，并且后面还有帧时，丢弃。
/// 帧率高于屏幕刷新率的视频会一直保持这么多的落后，所以不能太大；但要大于一个刷新周期，留出抖动的余量
static constexpr int64_t SYNC_LATE_US = 50 * 1000;
/// 视频解码落后音频超过这个值时，暂停音频等待视频
static constexpr int64_t SYNC_WAIT_VIDEO_US = 150 * 1000;
/// 时间戳变化超过这个值，认为是跳变
static constexpr int64_t SYNC_JUMP_US = 1000 * 1000;
/// 音频最多等待视频的时间。视频一直解不出来时也要能听到声音
static constexpr int64_t MAX_AUDIO_BLOCK_US = 2000 * 1000;
/// 起播时视频最多等待音频的时间
static constexpr int64_t MAX_VIDEO_BLOCK_US = 1000 * 1000;
/// 视频时钟和音频时钟的平均偏差超过这个值时，微调视频时钟的速度，直到偏差小于SYNC_ADJUSTED_US。
/// 在这之内不处理：音频时钟自己就有几十毫秒的抖动，而画面均匀比这点偏差更重要
static constexpr int64_t SYNC_ADJUST_US = 100 * 1000;
static constexpr int64_t SYNC_ADJUSTED_US = 10 * 1000;
static constexpr double SYNC_ADJUST_SPEED = 0.05;
/// 偏差超过这个值时，视频时钟直接对齐音频。例如音频断供或者时间戳跳变
static constexpr int64_t SYNC_ALIGN_US = 500 * 1000;
/// 滑动平均的长度，每次vsync计算一次，相当于0.5~1秒
static constexpr int SYNC_AVERAGE_COUNT = 64;
/// 没有音频参考时，视频时钟与实际显示的帧偏差超过这个值，重新对齐
static constexpr int64_t VIDEO_CLOCK_REBASE_US = 100 * 1000;
/// 音频比视频时钟提前这么多就可以开始送出，抵消取数据的周期
static constexpr int64_t AUDIO_START_AHEAD_US = 40 * 1000;

PlayerCore::SyncEngine::SyncEngine(PlayerCore *owner) : owner(owner) {}

PlayerCore::SyncEngine::~SyncEngine() {
    reset();
}

void PlayerCore::SyncEngine::reset() {
    {
        lock_guard<mutex> lock(videoMutex);
        delete pendingVideoFrame;
        pendingVideoFrame = nullptr;
        firstVideoShown = false;
        firstVideoReady = false;
        videoBlockedSinceUS = 0;
        starveAudio = false;
        lastShownVideoPts = 0;
        videoEOS = false;
    }
    {
        lock_guard<mutex> lock(audioMutex);
        delete pendingAudioFrame;
        pendingAudioFrame = nullptr;
        audioBlockedSinceUS = 0;
        audioDraining = false;
        audioEOS = false;
        audioStartsLate = false;
    }
    lock_guard<mutex> lock(clockMutex);
    audioClock = Clock();
    videoClock = Clock();
    averageDiffUS = 0;
    clockJumpedBack = false;
}

// region clock

int64_t PlayerCore::SyncEngine::nowLocked() const {
    return running ? getSteadyClockMicros() : frozenAtUS;
}

void PlayerCore::SyncEngine::setRunning(bool run) {
    lock_guard<mutex> lock(clockMutex);
    if (running == run) {
        return;
    }
    const int64_t now = getSteadyClockMicros();
    if (run) {
        // 把暂停的这段时间从时钟里扣除
        audioClock.updateTimeUS += now - frozenAtUS;
        videoClock.updateTimeUS += now - frozenAtUS;
    } else {
        frozenAtUS = now;
    }
    running = run;
}

int64_t PlayerCore::SyncEngine::clockValueLocked(const Clock &clock, bool limitElapsed) const {
    return clockValueAtLocked(clock, limitElapsed, nowLocked());
}

int64_t PlayerCore::SyncEngine::clockValueAtLocked(const Clock &clock, bool limitElapsed, int64_t timeUS) const {
    int64_t elapsed = max<int64_t>(0, timeUS - clock.updateTimeUS);
    if (limitElapsed) {
        elapsed = min(elapsed, clock.maxElapsedUS);
    }
    return clock.ptsUS + (int64_t) (elapsed * clock.speed);
}

bool PlayerCore::SyncEngine::getMediaClock(int64_t &ptsUS) {
    return getMediaClockAt(getSteadyClockMicros(), ptsUS);
}

bool PlayerCore::SyncEngine::getMediaClockAt(int64_t timeUS, int64_t &ptsUS) {
    lock_guard<mutex> lock(clockMutex);
    if (!running) {
        timeUS = frozenAtUS;
    }
    // 音频结束后以视频为准，没有视频时才继续使用音频时钟
    if (hasAudioReferenceLocked() || (audioClock.valid && !videoClock.valid)) {
        // 音频断供时时钟要停下来；数据已经全部送出则自由前进，让剩下的视频继续播放
        ptsUS = clockValueAtLocked(audioClock, !audioDraining, timeUS);
        return true;
    }
    if (videoClock.valid) {
        ptsUS = clockValueAtLocked(videoClock, false, timeUS);
        return true;
    }
    return false;
}

bool PlayerCore::SyncEngine::getVideoClockAt(int64_t timeUS, int64_t &ptsUS) {
    lock_guard<mutex> lock(clockMutex);
    if (!videoClock.valid) {
        return false;
    }
    ptsUS = clockValueAtLocked(videoClock, false, running ? timeUS : frozenAtUS);
    return true;
}

void PlayerCore::SyncEngine::setVideoClockLocked(int64_t ptsUS, int64_t timeUS, double speed) {
    videoClock.valid = true;
    videoClock.ptsUS = ptsUS;
    videoClock.updateTimeUS = timeUS;
    videoClock.speed = speed;
    averageDiffUS = 0;
}

bool PlayerCore::SyncEngine::hasAudioReferenceLocked() const {
    return owner->hasAudio && audioClock.valid && !audioEOS;
}

void PlayerCore::SyncEngine::updateAudioPtsImpl(int64_t ptsUS, int64_t durationUS) {
    {
        lock_guard<mutex> lock(clockMutex);
        if (audioClock.valid && ptsUS < clockValueLocked(audioClock, true) - SYNC_JUMP_US) {
            LOGW(TAG, "audio pts jumps back to %.3f s", ptsUS / 1000000.0);
            if (videoClock.valid) {
                setVideoClockLocked(ptsUS, nowLocked());
            }
            clockJumpedBack = true;
        }
        audioClock.valid = true;
        audioClock.ptsUS = ptsUS;
        audioClock.updateTimeUS = nowLocked();
        audioClock.maxElapsedUS = durationUS;
    }
    owner->maybeReportProgress();
}

void PlayerCore::SyncEngine::updateVideoPtsImpl(int64_t ptsUS) {
    {
        lock_guard<mutex> lock(clockMutex);
        // 正常情况下时钟自由前进，而不是每帧都对齐，否则显示的抖动会累积成整体变慢
        if (!videoClock.valid || (!hasAudioReferenceLocked() &&
                                  llabs(clockValueLocked(videoClock, false) - ptsUS) > VIDEO_CLOCK_REBASE_US)) {
            setVideoClockLocked(ptsUS, nowLocked());
        }
    }
    owner->maybeReportProgress();
}

// endregion

// region audio

bool PlayerCore::SyncEngine::canTakeFrames() const {
    return owner->decoder->isPlaying() && !owner->decoder->isSeeking();
}

bool PlayerCore::SyncEngine::shouldHoldAudio(int64_t ptsUS) {
    if (!owner->hasVideo || videoEOS) {
        return false;
    }

    // 画面解出来之前不放声音；视频解码跟不上时，停下来等
    if (!firstVideoReady || starveAudio) {
        const int64_t now = getSteadyClockMicros();
        if (audioBlockedSinceUS == 0) {
            audioBlockedSinceUS = now;
        }
        return now - audioBlockedSinceUS < MAX_AUDIO_BLOCK_US;
    }
    audioBlockedSinceUS = 0;

    lock_guard<mutex> lock(clockMutex);
    if (audioClock.valid) {
        return false;
    }
    // 音频比视频开始得晚，等视频时钟走到这里再开始
    if (videoClock.valid) {
        return ptsUS > clockValueLocked(videoClock, false) + AUDIO_START_AHEAD_US;
    }
    audioStartsLate = ptsUS > firstVideoPts + AUDIO_START_AHEAD_US;
    return audioStartsLate;
}

FrameWrapper *PlayerCore::SyncEngine::requireAudioImpl() {
    lock_guard<mutex> lock(audioMutex);
    if (!canTakeFrames()) {
        audioBlockedSinceUS = 0;
        return nullptr;
    }
    if (audioEOS) {
        return nullptr;
    }
    if (!pendingAudioFrame) {
        pendingAudioFrame = owner->decoder->requireAudio();
    }
    if (!pendingAudioFrame) {
        return nullptr;
    }
    if (pendingAudioFrame->isEOS()) {
        audioDraining = true;
        {
            // 设备缓存里还有没放完的声音，时钟以听到的为准，走到结尾才算真正结束，否则最后一小段会被截掉
            lock_guard<mutex> clockLock(clockMutex);
            if (audioClock.valid && clockValueLocked(audioClock, false) < audioEndPtsUS) {
                return nullptr;
            }
        }
        LOGD(TAG, "audio EOS");
        delete pendingAudioFrame;
        pendingAudioFrame = nullptr;
        audioEOS = true;
        owner->checkCompleted();
        return nullptr;
    }
    if (shouldHoldAudio(pendingAudioFrame->pts())) {
        return nullptr;
    }
    FrameWrapper *frame = pendingAudioFrame;
    pendingAudioFrame = nullptr;
    audioEndPtsUS = frame->pts();
    if (frame->sampleRate() > 0) {
        audioEndPtsUS += (int64_t) frame->sampleCount() * 1000000 / frame->sampleRate();
    }
    return frame;
}

// endregion

// region video

bool PlayerCore::SyncEngine::shouldHoldVideo(int64_t timeUS) {
    lock_guard<mutex> lock(clockMutex);
    if (audioEOS && !firstVideoShown) {
        // seek到音频结束之后的位置时，仍然可能读到音频的最后一小段，时钟会停在很早的地方，不能用它
        videoClock = Clock();
        return false;
    }
    if (videoClock.valid || !owner->hasAudio || audioStartsLate) {
        return false;
    }
    if (audioClock.valid) {
        // 此时声音还在设备的缓存里，第一帧会等到声音真正播出来时才显示
        setVideoClockLocked(clockValueAtLocked(audioClock, true, timeUS), timeUS);
        return false;
    }
    const int64_t now = getSteadyClockMicros();
    if (videoBlockedSinceUS == 0) {
        videoBlockedSinceUS = now;
    }
    if (now - videoBlockedSinceUS < MAX_VIDEO_BLOCK_US) {
        return true;
    }
    LOGW(TAG, "audio does not start, play video first");
    return false;
}

void PlayerCore::SyncEngine::correctVideoClock(int64_t timeUS) {
    lock_guard<mutex> lock(clockMutex);
    if (!videoClock.valid) {
        return;
    }
    const int64_t videoPts = clockValueAtLocked(videoClock, false, timeUS);
    if (!hasAudioReferenceLocked()) {
        averageDiffUS = 0;
        if (videoClock.speed != 1) {
            setVideoClockLocked(videoPts, timeUS);
        }
        return;
    }

    const int64_t audioPts = clockValueAtLocked(audioClock, !audioDraining, timeUS);
    const int64_t diff = videoPts - audioPts;
    if (llabs(diff) > SYNC_ALIGN_US) {
        LOGI(TAG, "align video clock to audio, diff = %.1f ms", diff / 1000.0);
        setVideoClockLocked(audioPts, timeUS);
        return;
    }

    averageDiffUS += (diff - averageDiffUS) / SYNC_AVERAGE_COUNT;
    if (videoClock.speed == 1) {
        if (fabs(averageDiffUS) > SYNC_ADJUST_US) {
            LOGI(TAG, "start adjusting video clock, diff = %.1f ms", averageDiffUS / 1000);
            const double average = averageDiffUS;
            setVideoClockLocked(videoPts, timeUS, average > 0 ? 1 - SYNC_ADJUST_SPEED : 1 + SYNC_ADJUST_SPEED);
            averageDiffUS = average;
        }
    } else if (videoClock.speed < 1 ? averageDiffUS < SYNC_ADJUSTED_US : averageDiffUS > -SYNC_ADJUSTED_US) {
        LOGI(TAG, "stop adjusting video clock, diff = %.1f ms", averageDiffUS / 1000);
        setVideoClockLocked(videoPts, timeUS);
    }
}

FrameWrapper *PlayerCore::SyncEngine::requireVideoImpl(int64_t timeUS) {
    lock_guard<mutex> lock(videoMutex);
    if (!canTakeFrames() || videoEOS) {
        videoBlockedSinceUS = 0;
        return nullptr;
    }
    correctVideoClock(timeUS);

    while (true) {
        if (!pendingVideoFrame) {
            pendingVideoFrame = owner->decoder->requireVideo();
        }
        if (!pendingVideoFrame) {
            // 只有确实没有解出帧才算落后。如果手里有帧只是没到时间，说明视频本身帧间隔就很长
            int64_t mediaClock = 0;
            if (firstVideoShown && getMediaClockAt(timeUS, mediaClock) &&
                mediaClock - lastShownVideoPts > SYNC_WAIT_VIDEO_US) {
                starveAudio = true;
            }
            return nullptr;
        }
        starveAudio = false;

        if (pendingVideoFrame->isEOS()) {
            LOGD(TAG, "video EOS");
            delete pendingVideoFrame;
            pendingVideoFrame = nullptr;
            videoEOS = true;
            owner->checkCompleted();
            return nullptr;
        }

        const int64_t pts = pendingVideoFrame->pts();
        if (!firstVideoReady) {
            firstVideoPts = pts;
            firstVideoReady = true;
        }
        if (shouldHoldVideo(timeUS)) {
            return nullptr;
        }

        // 要先于时钟读取，这样发现回退时，读到的一定是回退之后的时钟
        const bool jumpedBack = clockJumpedBack;
        int64_t clock = 0;
        // 时钟还没有建立，说明视频不用等音频，第一帧立即显示
        if (getVideoClockAt(timeUS, clock)) {
            if (jumpedBack) {
                if (pts > clock + SYNC_JUMP_US) {
                    delete pendingVideoFrame;
                    pendingVideoFrame = nullptr;
                    continue;
                }
                clockJumpedBack = false;
            }
            if (pts > clock) {
                return nullptr;
            }
            if (pts < clock - SYNC_LATE_US) {
                if (FrameWrapper *next = owner->decoder->requireVideo()) {
                    LOGV(TAG, "drop late frame, pts = %.3f s, clock = %.3f s", pts / 1000000.0, clock / 1000000.0);
                    delete pendingVideoFrame;
                    pendingVideoFrame = next;
                    continue;
                }
            }
        }

        FrameWrapper *frame = pendingVideoFrame;
        pendingVideoFrame = nullptr;
        lastShownVideoPts = frame->pts();
        firstVideoShown = true;
        return frame;
    }
}

// endregion

FrameWrapper *PlayerCore::SyncEngine::requireAudio(void *userData) {
    return static_cast<SyncEngine *>(userData)->requireAudioImpl();
}

void PlayerCore::SyncEngine::updateAudioPts(void *userData, int64_t ptsUS, int64_t durationUS) {
    static_cast<SyncEngine *>(userData)->updateAudioPtsImpl(ptsUS, durationUS);
}

FrameWrapper *PlayerCore::SyncEngine::requireVideo(void *userData, int64_t timeUS) {
    return static_cast<SyncEngine *>(userData)->requireVideoImpl(timeUS);
}

void PlayerCore::SyncEngine::updateVideoPts(void *userData, int64_t ptsUS) {
    static_cast<SyncEngine *>(userData)->updateVideoPtsImpl(ptsUS);
}

shared_ptr<const SubtitleOverlay> PlayerCore::SyncEngine::requireSubtitle(void *userData, int64_t ptsUS, int width,
                                                                          int height) {
    auto *self = static_cast<SyncEngine *>(userData);
    if (ptsUS == AV_NOPTS_VALUE && !self->getMediaClock(ptsUS)) {
        return nullptr;
    }
    return self->owner->subtitleRenderer.getOverlay(ptsUS, width, height);
}
