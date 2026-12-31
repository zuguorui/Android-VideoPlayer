#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

#include "defines/ScaleType.h"
#include "interface/IAudioStreamCallback.h"
#include "interface/IFFmpegDecoderCallback.h"
#include "interface/IPlayCallback.h"
#include "interface/IVideoStreamCallback.h"
#include "model/AudioStreamInfo.h"
#include "model/FileDesc.h"
#include "model/FrameWrapper.h"
#include "model/SubtitleStreamInfo.h"
#include "model/VideoStreamInfo.h"
#include "subtitle/SubtitleRenderer.h"

class FFmpegDecoder;
class IAudioOutput;
class IVideoOutput;
class TaskQueue;

/**
 * 播放统筹类，把解码器、音视频输出和音画同步组合在一起。
 *
 * 对外的控制接口线程安全。时间单位都是微秒。
 * 不能在IPlayCallback的回调里直接删除PlayerCore，回调返回后还会用到它的成员。
 */
class PlayerCore : private IAudioStreamCallback, private IVideoStreamCallback, private IFFmpegDecoderCallback {
public:
    PlayerCore();
    ~PlayerCore() override;
    PlayerCore(const PlayerCore &) = delete;
    PlayerCore &operator=(const PlayerCore &) = delete;

    /// 平台相关的显示目标，Android为ANativeWindow。可以在播放中更换，为空时继续播放但不显示画面。
    /// 要显示视频的话，open时不能为空。更换之前必须保持有效，返回后不会再使用旧的
    void setSurface(void *surface);
    void setScreenSize(int width, int height);
    void setVideoScaleType(ScaleType type);
    /// 字幕使用的fontconfig配置文件，下一次open时生效
    void setSubtitleFontConfig(const std::string &path);
    /// 返回后不会再调用旧的callback
    void setPlayCallback(IPlayCallback *callback);

    bool open(const FileDesc &fileDesc);
    void close();

    bool play();
    void pause();
    /// 异步执行，完成后回调onSeekStateChanged(false)
    void seek(int64_t ptsUS);
    bool isPlaying();

    int64_t getDurationUS();
    int64_t getPositionUS();

    std::vector<AudioStreamInfo> getAudioStreamsInfo();
    std::vector<VideoStreamInfo> getVideoStreamsInfo();
    std::vector<SubtitleStreamInfo> getSubtitleStreamsInfo();

    int getCurrentVideoStreamIndex();
    int getCurrentAudioStreamIndex();
    /// 没有字幕时为-1
    int getCurrentSubtitleStreamIndex();

    /// 切换轨道并从当前位置继续，序号不存在则关闭该类轨道
    bool selectVideoStream(int streamIndex);
    /// 同上。新的音轨无法播放时恢复原来的音轨，并返回false
    bool selectAudioStream(int streamIndex);
    /// 序号不存在则关闭字幕。新的字幕无法打开时恢复原来的，并返回false
    bool selectSubtitleStream(int streamIndex);

    /**
     * 音画同步。从FFmpegDecoder取帧，按媒体时钟决定何时交给输出端。
     *
     * 有音频时以音频为主时钟；没有音频，或者音频还没有开始时，以视频为时钟。
     * 视频始终按自己的时钟显示，音频时钟只用来检查偏差：音频回调的时间不均匀，直接用它选帧会让画面忽快忽慢。
     * requireAudio在音频线程调用，requireVideo在渲染线程调用。
     */
    class SyncEngine {
    public:
        explicit SyncEngine(PlayerCore *owner);
        ~SyncEngine();
        SyncEngine(const SyncEngine &) = delete;
        SyncEngine &operator=(const SyncEngine &) = delete;

        /// 清除时钟和手里的帧
        void reset();
        /// 暂停时冻结时钟
        void setRunning(bool running);
        /// 时钟还没有建立时返回false
        bool getMediaClock(int64_t &ptsUS);

        bool isAudioEOS() const { return audioEOS; }
        bool isVideoEOS() const { return videoEOS; }

        static FrameWrapper *requireAudio(void *userData);
        static void updateAudioPts(void *userData, int64_t ptsUS, int64_t durationUS);
        static FrameWrapper *requireVideo(void *userData, int64_t timeUS);
        static void updateVideoPts(void *userData, int64_t ptsUS);
        static std::shared_ptr<const SubtitleOverlay> requireSubtitle(void *userData, int64_t ptsUS, int width,
                                                                      int height);

    private:
        struct Clock {
            bool valid = false;
            int64_t ptsUS = 0;
            int64_t updateTimeUS = 0;
            /// 最多可以外推的时长。数据断供时时钟会停在这里
            int64_t maxElapsedUS = 0;
            /// 前进的速度，只有视频追赶或等待音频时才不是1
            double speed = 1;
        };

        PlayerCore *owner;

        /// 保护时钟
        std::mutex clockMutex;
        Clock audioClock;
        Clock videoClock;
        /// 视频时钟比音频时钟快多少的滑动平均
        double averageDiffUS = 0;
        bool running = false;
        int64_t frozenAtUS = 0;
        /// 音频时间戳发生了回退（例如拼接的流），需要丢弃还停留在旧时间线上的视频帧
        std::atomic_bool clockJumpedBack{false};

        std::mutex audioMutex;
        FrameWrapper *pendingAudioFrame = nullptr;
        /// 音频从什么时候开始等待视频，0表示没有在等
        int64_t audioBlockedSinceUS = 0;
        /// 已经送出的音频在什么时间戳结束
        int64_t audioEndPtsUS = 0;

        std::mutex videoMutex;
        FrameWrapper *pendingVideoFrame = nullptr;
        /// 视频从什么时候开始等音频起播，0表示没有在等
        int64_t videoBlockedSinceUS = 0;

        /// 第一帧画面已经解出来，音频可以开始了
        std::atomic_bool firstVideoReady{false};
        std::atomic<int64_t> firstVideoPts{0};
        /// 音频开头比视频晚，视频不用等它
        std::atomic_bool audioStartsLate{false};
        std::atomic_bool firstVideoShown{false};
        /// 视频解码跟不上，让音频停下来等
        std::atomic_bool starveAudio{false};
        std::atomic<int64_t> lastShownVideoPts{0};
        /// 音频数据已经全部送出，正在等设备把缓存里的声音放完
        std::atomic_bool audioDraining{false};
        std::atomic_bool audioEOS{false};
        std::atomic_bool videoEOS{false};

        FrameWrapper *requireAudioImpl();
        FrameWrapper *requireVideoImpl(int64_t timeUS);
        void updateAudioPtsImpl(int64_t ptsUS, int64_t durationUS);
        void updateVideoPtsImpl(int64_t ptsUS);

        bool shouldHoldAudio(int64_t ptsUS);
        /// 起播时是否要继续等音频。音频已经开始时，让视频时钟从音频时钟的位置起步
        bool shouldHoldVideo(int64_t timeUS);
        /// 偏差过大时调整视频时钟，靠近音频时钟
        void correctVideoClock(int64_t timeUS);
        bool canTakeFrames() const;

        /// timeUS时刻的媒体时钟，时间使用steady_clock
        bool getMediaClockAt(int64_t timeUS, int64_t &ptsUS);
        bool getVideoClockAt(int64_t timeUS, int64_t &ptsUS);
        void setVideoClockLocked(int64_t ptsUS, int64_t timeUS, double speed = 1);
        /// 音频时钟是否可以作为视频的参考
        bool hasAudioReferenceLocked() const;
        int64_t nowLocked() const;
        int64_t clockValueLocked(const Clock &clock, bool limitElapsed) const;
        int64_t clockValueAtLocked(const Clock &clock, bool limitElapsed, int64_t timeUS) const;
    };

private:
    /// 串行化所有控制操作。渲染线程、音频线程和seek线程都不能获取它，否则停止它们时会死锁
    std::mutex controlLock;

    /// 只执行对外的回调和播放完成的处理
    TaskQueue *taskQueue = nullptr;
    FFmpegDecoder *decoder = nullptr;
    IAudioOutput *audioOutput = nullptr;
    IVideoOutput *videoOutput = nullptr;
    SyncEngine sync;
    SubtitleRenderer subtitleRenderer;

    std::recursive_mutex callbackMutex;
    IPlayCallback *playCallback = nullptr;

    void *surface = nullptr;
    int screenWidth = 0;
    int screenHeight = 0;
    ScaleType videoScaleType = ScaleType::FIT;

    bool opened = false;
    std::atomic_bool hasAudio{false};
    std::atomic_bool hasVideo{false};
    std::atomic_bool completed{false};
    /// 每次open/close/seek后变化，用来识别过期的播放完成消息
    std::atomic<int> generation{0};
    std::atomic<int64_t> lastSeekUS{0};
    std::atomic<int64_t> lastProgressMS{-1};

    void closeLocked();
    void pauseLocked();
    void resumeOutputs();
    void closeAudioOutput();
    void closeVideoOutput();
    /// 按解码器当前的字幕轨启动渲染，没有字幕时不启动
    void startSubtitleRenderer();
    /// 输出端打不开时关闭对应的轨道，否则另一路会一直等它
    void dropTracksWithoutOutput();
    /// 更换音频轨和对应的输出，解码器和输出都能打开才算成功
    bool switchAudioStreamLocked(int streamIndex);
    /// 切换轨道后，从position重新读取数据
    void refreshAfterSelect(int64_t position);

    void notify(std::function<void(IPlayCallback *)> &&action);
    void maybeReportProgress();
    void checkCompleted();
    void handleCompleted(int gen);

    void onFormatChanged(const AudioFormat *format) override;
    AVBufferRef *onPrepareHWDevice(const AVCodecParameters *params) override;
    void onFormatChanged(const VideoFormat *format) override;
    void onSeekStateChanged(bool isSeeking) override;
};
