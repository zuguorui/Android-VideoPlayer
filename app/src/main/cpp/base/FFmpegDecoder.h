#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "interface/IAudioStreamCallback.h"
#include "interface/ICodec.h"
#include "interface/IFFmpegDecoderCallback.h"
#include "interface/IVideoStreamCallback.h"
#include "model/AudioStreamInfo.h"
#include "model/FrameWrapper.h"
#include "model/PacketWrapper.h"
#include "model/StreamInfo.h"
#include "model/StreamState.h"
#include "model/SubtitleConfig.h"
#include "model/SubtitleFrame.h"
#include "model/SubtitleStreamInfo.h"
#include "model/VideoStreamInfo.h"
#include "util/ThreadSafeQueue.h"

extern "C" {
#include "FFmpeg/libavformat/avformat.h"
}

/**
 * 解封装 + 解码。管理轨道的选择和切换，解码后的帧放在队列里，由使用者主动取走。
 *
 * open/close/play/pause/select*由同一个控制方调用，不保证它们之间的线程安全。
 * seek是异步的，在单独的线程执行，可以连续调用，只有最后一次会生效。
 *
 * 所有时间单位都是微秒。
 */
class FFmpegDecoder {
public:
    FFmpegDecoder() = default;
    FFmpegDecoder(const FFmpegDecoder &) = delete;
    FFmpegDecoder &operator=(const FFmpegDecoder &) = delete;
    ~FFmpegDecoder();

    /// params: 传给FFmpeg的选项，形如 "key=value" 或 "key"
    bool open(const char *path, const std::vector<std::string> &params);

    /// 停止所有线程，此后requireAudio/requireVideo只会返回空。
    /// 与close分开，是因为外部必须在这两步之间释放手里的硬解帧，见FrameWrapper。
    void stop();
    void close();

    void play();
    void pause();
    /// 默认落在目标之前最近的关键帧。accurate为true时丢弃关键帧到目标之间的数据，从目标位置开始输出
    void seek(int64_t ptsUS, bool accurate = false);

    bool isPlaying() const;
    bool isSeeking() const;
    /// 等待正在进行的seek完成
    void waitSeekFinished();

    int64_t getDurationUS() const;

    void setAudioStreamCallback(IAudioStreamCallback *callback);
    void setVideoStreamCallback(IVideoStreamCallback *callback);
    void setDecoderCallback(IFFmpegDecoderCallback *callback);

    std::vector<AudioStreamInfo> getAudioStreamsInfo() const;
    std::vector<VideoStreamInfo> getVideoStreamsInfo() const;
    std::vector<SubtitleStreamInfo> getSubtitleStreamsInfo() const;

    int getCurrentVideoStreamIndex() const;
    int getCurrentAudioStreamIndex() const;
    /// 没有字幕时为-1
    int getCurrentSubtitleStreamIndex() const;
    /// 当前字幕轨的信息，没有字幕时返回false。里面的字体在close之前有效
    bool getSubtitleConfig(SubtitleConfig &config) const;
    /// 见SubtitleFrame::serial
    int getSubtitleSerial() const;

    /// 切换视频轨，序号不存在则关闭视频。调用前必须释放所有视频帧。
    bool selectVideoStream(int streamIndex);
    /// 切换音频轨，序号不存在则关闭音频。调用前必须释放所有音频帧。
    bool selectAudioStream(int streamIndex);
    /// 切换字幕轨，序号不存在则关闭字幕
    bool selectSubtitleStream(int streamIndex);

    /// 取下一帧，返回的对象归调用者所有。没有数据时返回空，流结束时返回带FLAG_EOS的空帧。
    FrameWrapper *requireAudio();
    FrameWrapper *requireVideo();
    /// 取下一条字幕，返回的对象归调用者所有，没有时返回空
    SubtitleFrame *requireSubtitle();

private:
    /// 一条正在解码的轨道
    struct Track {
        const char *name;
        ICodec *codec = nullptr;
        StreamState state;
        ThreadSafeQueue<PacketWrapper *> packetQueue;
        ThreadSafeQueue<FrameWrapper *> frameQueue;
        int maxFrameCount = 0;
        /// 已经取出但解码器还没接收的packet。只由解码线程访问，跨越暂停保留，避免丢失
        PacketWrapper *inflightPacket = nullptr;
        /// 用于推算缺失的时间戳，单位为state.timeBase
        int64_t nextPts = AV_NOPTS_VALUE;
        /// 精确seek的目标，在它之前结束的帧直接丢弃，单位为state.timeBase。AV_NOPTS_VALUE表示不丢
        int64_t dropBeforePts = AV_NOPTS_VALUE;

        std::thread *decodeThread = nullptr;
        std::atomic_bool stopFlag{false};
        /// 解码器在运行中失效（例如硬件解码器被系统回收）。这一路按播放结束处理，seek后会重新尝试
        std::atomic_bool failed{false};

        explicit Track(const char *name) : name(name) {}
        bool isActive() const { return codec != nullptr && state.streamIndex >= 0; }
        /// 是否还需要读取数据
        bool needsPackets() const { return isActive() && !failed; }
    };

    /// 字幕的数据量很小，在读线程里直接解码。它不影响读取的进度，也不参与播放完成的判断
    struct SubtitleTrack {
        AVCodecContext *codecCtx = nullptr;
        int streamIndex = -1;
        ThreadSafeQueue<SubtitleFrame *> frameQueue;
        std::atomic_int serial{0};
    };

    Track audioTrack{"audio"};
    Track videoTrack{"video"};
    SubtitleTrack subtitleTrack;

    IAudioStreamCallback *audioStreamCallback = nullptr;
    IVideoStreamCallback *videoStreamCallback = nullptr;
    IFFmpegDecoderCallback *decoderCallback = nullptr;

    AVFormatContext *formatCtx = nullptr;
    int64_t durationUS = 0;

    std::map<int, StreamInfo> audioStreamMap;
    std::map<int, StreamInfo> videoStreamMap;
    std::map<int, StreamInfo> subtitleStreamMap;

    std::thread *readStreamThread = nullptr;
    std::atomic_bool stopReadFlag{false};
    /// 请求停止读线程的时刻，见decodeInterruptCb
    std::atomic<int64_t> stopReadTimeUS{0};
    /// 正在关闭，立即中断所有阻塞的IO
    std::atomic_bool abortFlag{false};
    /// 已经读到文件末尾并送出了EOS，在seek之前不需要再读
    std::atomic_bool readFinished{false};

    /// 保护工作线程的启停。可以在持有它时获取seekLock，反之不行
    std::mutex workerLock;
    std::atomic_bool playRequested{false};

    std::thread *seekThread = nullptr;
    std::mutex seekLock;
    std::condition_variable seekCond;
    bool stopSeekFlag = false;
    bool seekPending = false;
    int64_t seekTargetUS = 0;
    bool seekAccurate = false;
    std::atomic_bool seekingFlag{false};

    bool setupStreams();
    void parseAudioStream(AVStream *stream);
    void parseVideoStream(AVStream *stream);
    void parseSubtitleStream(AVStream *stream);
    void openDefaultSubtitle();

    bool openAudioTrack(StreamInfo &info);
    bool openVideoTrack(StreamInfo &info);
    void notifyAudioFormat(const StreamInfo &info);
    void notifyVideoFormat(const StreamInfo &info);
    void closeTrack(Track &track);
    bool selectStream(Track &track, std::map<int, StreamInfo> &streams, int streamIndex);

    static void flushTrack(Track &track);

    bool openSubtitleTrack(int streamIndex);
    void closeSubtitleTrack();
    void flushSubtitleTrack();
    void decodeSubtitle(const AVPacket *packet);

    // 以下两个方法需要持有workerLock
    void startWorkersLocked();
    void stopWorkersLocked();

    void readStreamLoop();
    bool canEnqueuePacket();
    void enqueueEOS();

    void decodeLoop(Track &track);
    void fixFrameTimestamp(Track &track, AVFrame *frame) const;

    void startSeekThread();
    void stopSeekThread();
    void seekLoop();
    void doSeek(int64_t posUS, bool accurate);

    static int decodeInterruptCb(void *opaque);
    static FrameWrapper *popFrame(Track &track);
};
