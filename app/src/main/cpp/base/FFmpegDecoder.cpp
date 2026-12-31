#include "FFmpegDecoder.h"

#include <chrono>
#include <cmath>
#include <cstring>

#include "FFmpegCodec.h"
#include "defines/Constant.h"
#include "model/StreamInfoConvert.h"
#include "platform/Log.h"
#include "util/av_utils.h"
#include "util/utils.h"

extern "C" {
#include "FFmpeg/libavutil/display.h"
#include "FFmpeg/libavutil/mastering_display_metadata.h"
}

#define TAG "FFmpegDecoder"

using namespace std;

static constexpr int MAX_PACKET_COUNT = 50;
static constexpr int MAX_AUDIO_FRAME_COUNT = 50;
static constexpr int MAX_SW_VIDEO_FRAME_COUNT = 10;
/// 硬解帧占用着解码器的输出buffer，留得太多会让解码器没有buffer可用
static constexpr int MAX_HW_VIDEO_FRAME_COUNT = 3;
/// 停止读线程时，允许一次读操作自然完成的时间
static constexpr int64_t STOP_READ_GRACE_US = 300 * 1000;
static constexpr int MAX_CONTINUOUS_READ_ERROR = 50;
/// 解码器连续多少次返回外部错误时，认为它已经失效
static constexpr int MAX_CONTINUOUS_DECODE_ERROR = 30;
/// 字幕队列的上限，超过时丢掉最早的。正常情况下很快会被取走，退到后台没有渲染时才会堆积
static constexpr int MAX_SUBTITLE_FRAME_COUNT = 100;

static void sleepMS(int ms) {
    this_thread::sleep_for(chrono::milliseconds(ms));
}

static void fillCommonStreamFields(StreamInfo &info, const AVStream *stream) {
    info.streamIndex = stream->index;
    info.type = stream->codecpar->codec_type;
    info.timeBase = stream->time_base;
    info.disposition = stream->disposition;
    info.codecName = avcodec_get_name(stream->codecpar->codec_id);
    if (const AVDictionaryEntry *lang = av_dict_get(stream->metadata, "language", nullptr, 0)) {
        info.language = lang->value;
    }
    if (const AVDictionaryEntry *title = av_dict_get(stream->metadata, "title", nullptr, 0)) {
        info.title = title->value;
    }
}

static void parseParams(AVDictionary **options, const vector<string> &params) {
    for (const auto &param : params) {
        size_t start = (!param.empty() && param[0] == '-') ? 1 : 0;
        size_t pos = param.find('=');
        string key = param.substr(start, pos == string::npos ? string::npos : pos - start);
        string value = pos == string::npos ? "1" : param.substr(pos + 1);
        if (!key.empty()) {
            av_dict_set(options, key.c_str(), value.c_str(), 0);
        }
    }
}

/// 文件里的附件是不是字体
static bool isFontAttachment(const AVStream *stream) {
    const AVCodecParameters *par = stream->codecpar;
    if (par->codec_type != AVMEDIA_TYPE_ATTACHMENT || !par->extradata || par->extradata_size <= 0) {
        return false;
    }
    if (par->codec_id == AV_CODEC_ID_TTF || par->codec_id == AV_CODEC_ID_OTF) {
        return true;
    }
    const AVDictionaryEntry *mimeType = av_dict_get(stream->metadata, "mimetype", nullptr, 0);
    return mimeType && strstr(mimeType->value, "font");
}

/// 复制图像字幕的一块。data[0]是调色板的序号，data[1]是调色板
static bool copySubtitleBitmap(const AVSubtitleRect *rect, SubtitleBitmap &out) {
    if (rect->w <= 0 || rect->h <= 0 || !rect->data[0] || !rect->data[1]) {
        return false;
    }
    out.x = rect->x;
    out.y = rect->y;
    out.width = rect->w;
    out.height = rect->h;
    out.indices.resize((size_t) rect->w * rect->h);
    for (int row = 0; row < rect->h; row++) {
        memcpy(out.indices.data() + (size_t) row * rect->w, rect->data[0] + (ptrdiff_t) row * rect->linesize[0],
               rect->w);
    }
    memcpy(out.palette.data(), rect->data[1], sizeof(out.palette));
    return true;
}

FFmpegDecoder::~FFmpegDecoder() {
    close();
}

// region open & close

bool FFmpegDecoder::open(const char *path, const vector<string> &params) {
    close();
    abortFlag = false;

    avformat_network_init();

    formatCtx = avformat_alloc_context();
    if (!formatCtx) {
        return false;
    }
    formatCtx->interrupt_callback.callback = decodeInterruptCb;
    formatCtx->interrupt_callback.opaque = this;

    AVDictionary *options = nullptr;
    parseParams(&options, params);
    // 失败时会释放formatCtx并置空
    int ret = avformat_open_input(&formatCtx, path, nullptr, &options);
    av_dict_free(&options);
    if (ret < 0) {
        LOGE(TAG, "avformat_open_input failed, err = %s", av_err2str(ret));
        close();
        return false;
    }

    if (!setupStreams()) {
        close();
        return false;
    }

    startSeekThread();
    return true;
}

void FFmpegDecoder::stop() {
    abortFlag = true;
    playRequested = false;
    stopSeekThread();
    {
        lock_guard<mutex> lock(workerLock);
        stopWorkersLocked();
    }
    seekingFlag = false;
}

void FFmpegDecoder::close() {
    stop();

    closeTrack(audioTrack);
    closeTrack(videoTrack);
    closeSubtitleTrack();

    for (auto &kv : audioStreamMap) {
        av_channel_layout_uninit(&kv.second.channelLayout);
    }
    audioStreamMap.clear();
    videoStreamMap.clear();
    subtitleStreamMap.clear();

    avformat_close_input(&formatCtx);

    durationUS = 0;
    readFinished = false;
}

int FFmpegDecoder::decodeInterruptCb(void *opaque) {
    auto *self = static_cast<FFmpegDecoder *>(opaque);
    if (self->abortFlag.load(memory_order_relaxed)) {
        return 1;
    }
    // 暂停时不要立刻打断正在进行的读操作：AVIO一旦被打断会进入错误状态，demuxer也会丢掉读了一半的packet。
    // 只有网络卡住，迟迟不返回时才打断。
    return self->stopReadFlag.load(memory_order_acquire) &&
           getSteadyClockMicros() - self->stopReadTimeUS.load(memory_order_relaxed) > STOP_READ_GRACE_US;
}

bool FFmpegDecoder::setupStreams() {
    int ret = avformat_find_stream_info(formatCtx, nullptr);
    if (ret < 0) {
        LOGE(TAG, "avformat_find_stream_info failed, err = %s", av_err2str(ret));
        return false;
    }

    // AV_TIME_BASE就是微秒。直播流没有时长
    durationUS = formatCtx->duration != AV_NOPTS_VALUE ? formatCtx->duration : 0;
    LOGD(TAG, "duration = %.3f s", durationUS / 1000000.0);

    for (unsigned i = 0; i < formatCtx->nb_streams; i++) {
        AVStream *stream = formatCtx->streams[i];
        // 不需要的流，demuxer可以直接跳过，选中时再打开
        stream->discard = AVDISCARD_ALL;
        if (stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            parseAudioStream(stream);
        } else if (stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
                   !(stream->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
            // 音频文件的封面也是视频流，但只有一帧，不能参与播放
            parseVideoStream(stream);
        } else if (stream->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE) {
            parseSubtitleStream(stream);
        }
    }

    for (auto &kv : audioStreamMap) {
        if (openAudioTrack(kv.second)) {
            break;
        }
    }
    for (auto &kv : videoStreamMap) {
        if (openVideoTrack(kv.second)) {
            break;
        }
    }

    // 字幕叠加在画面上，没有视频就不需要
    if (videoTrack.isActive()) {
        openDefaultSubtitle();
    }

    LOGI(TAG, "select audio index = %d, video index = %d, subtitle index = %d", audioTrack.state.streamIndex,
         videoTrack.state.streamIndex, subtitleTrack.streamIndex);
    if (!audioTrack.isActive() && !videoTrack.isActive()) {
        LOGE(TAG, "neither audio stream nor video stream found");
        return false;
    }
    av_dump_format(formatCtx, 0, formatCtx->url, 0);
    return true;
}

void FFmpegDecoder::parseAudioStream(AVStream *stream) {
    StreamInfo info;
    fillCommonStreamFields(info, stream);
    info.sampleRate = stream->codecpar->sample_rate;
    info.sampleFormat = static_cast<AVSampleFormat>(stream->codecpar->format);
    if (stream->codecpar->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) {
        // 只知道声道数，按默认布局处理
        av_channel_layout_default(&info.channelLayout, stream->codecpar->ch_layout.nb_channels);
    } else {
        av_channel_layout_copy(&info.channelLayout, &stream->codecpar->ch_layout);
    }
    audioStreamMap[stream->index] = info;
}

void FFmpegDecoder::parseVideoStream(AVStream *stream) {
    const AVCodecParameters *par = stream->codecpar;
    StreamInfo info;
    fillCommonStreamFields(info, stream);
    info.width = par->width;
    info.height = par->height;
    info.fps = stream->avg_frame_rate.den ? (float) av_q2d(stream->avg_frame_rate) : 0.0f;
    info.pixelFormat = static_cast<AVPixelFormat>(par->format);
    info.colorSpace = par->color_space;
    info.colorRange = par->color_range;
    info.colorTrc = par->color_trc;
    info.colorPrimaries = par->color_primaries;

    for (int i = 0; i < par->nb_coded_side_data; i++) {
        const AVPacketSideData &sd = par->coded_side_data[i];
        if (sd.type == AV_PKT_DATA_DISPLAYMATRIX && sd.size >= 9 * sizeof(int32_t)) {
            double degree = av_display_rotation_get((const int32_t *) sd.data);
            info.rotate = isnan(degree) ? 0 : (int) round(degree);
        } else if (sd.type == AV_PKT_DATA_MASTERING_DISPLAY_METADATA) {
            const auto *md = (const AVMasteringDisplayMetadata *) sd.data;
            if (md->has_luminance) {
                info.masteringMaxLuminance = (float) av_q2d(md->max_luminance);
                info.masteringMinLuminance = (float) av_q2d(md->min_luminance);
            }
        } else if (sd.type == AV_PKT_DATA_CONTENT_LIGHT_LEVEL) {
            const auto *cl = (const AVContentLightMetadata *) sd.data;
            info.maxCLL = (float) cl->MaxCLL;
            info.maxFALL = (float) cl->MaxFALL;
        }
    }

    videoStreamMap[stream->index] = info;
    const char *pixFmtName = av_get_pix_fmt_name(info.pixelFormat);
    LOGD(TAG, "video stream %d: %s, %s, %dx%d, fps = %.2f, rotate = %d", info.streamIndex, info.codecName.c_str(),
         pixFmtName ? pixFmtName : "unknown", info.width, info.height, info.fps, info.rotate);
}

void FFmpegDecoder::parseSubtitleStream(AVStream *stream) {
    if (!avcodec_find_decoder(stream->codecpar->codec_id)) {
        LOGW(TAG, "no decoder for subtitle stream %d, %s", stream->index, avcodec_get_name(stream->codecpar->codec_id));
        return;
    }
    StreamInfo info;
    fillCommonStreamFields(info, stream);
    subtitleStreamMap[stream->index] = info;
    LOGD(TAG, "subtitle stream %d: %s, language = %s, title = %s", info.streamIndex, info.codecName.c_str(),
         info.language.c_str(), info.title.c_str());
}

void FFmpegDecoder::openDefaultSubtitle() {
    for (const bool onlyDefault : {true, false}) {
        for (const auto &kv : subtitleStreamMap) {
            if (onlyDefault && !(kv.second.disposition & AV_DISPOSITION_DEFAULT)) {
                continue;
            }
            if (openSubtitleTrack(kv.first)) {
                return;
            }
        }
    }
}

// endregion

// region track

bool FFmpegDecoder::openAudioTrack(StreamInfo &info) {
    AVStream *stream = formatCtx->streams[info.streamIndex];
    auto *codec = new FFmpegCodec();
    if (!codec->init(stream->codecpar, info.timeBase, nullptr, false)) {
        LOGE(TAG, "no decoder for audio stream %d", info.streamIndex);
        info.codecType = CodecType::NOT_SUPPORTED;
        delete codec;
        return false;
    }
    info.codecType = codec->getCodecType();
    if (codec->getSampleFormat() != AV_SAMPLE_FMT_NONE) {
        info.sampleFormat = codec->getSampleFormat();
    }

    audioTrack.codec = codec;
    audioTrack.maxFrameCount = MAX_AUDIO_FRAME_COUNT;
    audioTrack.state = StreamState();
    audioTrack.state.streamIndex = info.streamIndex;
    audioTrack.state.timeBase = info.timeBase;
    audioTrack.state.sampleRate = info.sampleRate;
    stream->discard = AVDISCARD_DEFAULT;

    notifyAudioFormat(info);
    return true;
}

bool FFmpegDecoder::openVideoTrack(StreamInfo &info) {
    AVStream *stream = formatCtx->streams[info.streamIndex];
    auto *codec = new FFmpegCodec();

    // 先向外部要硬解的输出目标，不支持或者打开失败就退回软解
    AVBufferRef *hwDevice = videoStreamCallback ? videoStreamCallback->onPrepareHWDevice(stream->codecpar) : nullptr;
    bool success = hwDevice && codec->init(stream->codecpar, info.timeBase, hwDevice, false);
    av_buffer_unref(&hwDevice);
    if (!success) {
        LOGI(TAG, "use software decoder for video stream %d", info.streamIndex);
        success = codec->init(stream->codecpar, info.timeBase, nullptr, false);
    }
    if (!success) {
        LOGE(TAG, "no decoder for video stream %d", info.streamIndex);
        info.codecType = CodecType::NOT_SUPPORTED;
        delete codec;
        return false;
    }
    info.codecType = codec->getCodecType();

    videoTrack.codec = codec;
    videoTrack.maxFrameCount = info.codecType == CodecType::HW ? MAX_HW_VIDEO_FRAME_COUNT : MAX_SW_VIDEO_FRAME_COUNT;
    videoTrack.state = StreamState();
    videoTrack.state.streamIndex = info.streamIndex;
    videoTrack.state.timeBase = info.timeBase;
    videoTrack.state.fps = info.fps;
    stream->discard = AVDISCARD_DEFAULT;

    notifyVideoFormat(info);
    return true;
}

void FFmpegDecoder::notifyAudioFormat(const StreamInfo &info) {
    if (!audioStreamCallback) {
        return;
    }
    AudioFormat format;
    format.sampleRate = info.sampleRate;
    format.sampleFormat = info.sampleFormat;
    av_channel_layout_copy(&format.channelLayout, &info.channelLayout);
    audioStreamCallback->onFormatChanged(&format);
    av_channel_layout_uninit(&format.channelLayout);
}

void FFmpegDecoder::notifyVideoFormat(const StreamInfo &info) {
    if (!videoStreamCallback) {
        return;
    }
    VideoFormat format;
    format.width = info.width;
    format.height = info.height;
    format.pixelFormat = info.pixelFormat;
    if (info.codecType == CodecType::HW) {
        format.hwPixelFormat = videoTrack.codec->getPixelFormat();
    }
    format.bitDepth = videoFormatBitDepth(info.pixelFormat);
    format.colorSpace = info.colorSpace;
    format.colorRange = info.colorRange;
    format.colorTrc = info.colorTrc;
    format.colorPrimaries = info.colorPrimaries;
    format.isHDR = videoFormatIsHDRTrc(info.colorTrc) && format.bitDepth > 8;
    format.rotate = info.rotate;
    format.masteringMaxLuminance = info.masteringMaxLuminance;
    format.masteringMinLuminance = info.masteringMinLuminance;
    format.maxCLL = info.maxCLL;
    format.maxFALL = info.maxFALL;
    videoStreamCallback->onFormatChanged(&format);
}

void FFmpegDecoder::flushTrack(Track &track) {
    // 帧要在解码器flush或关闭之前释放，见FrameWrapper
    delete track.inflightPacket;
    track.inflightPacket = nullptr;
    track.nextPts = AV_NOPTS_VALUE;
    track.dropBeforePts = AV_NOPTS_VALUE;
    track.failed = false;
    track.packetQueue.clearAndDrain([](PacketWrapper *packet) { delete packet; });
    track.frameQueue.clearAndDrain([](FrameWrapper *frame) { delete frame; });
    if (track.codec) {
        track.codec->flush();
    }
}

void FFmpegDecoder::closeTrack(Track &track) {
    if (formatCtx && track.state.streamIndex >= 0) {
        formatCtx->streams[track.state.streamIndex]->discard = AVDISCARD_ALL;
    }
    flushTrack(track);
    delete track.codec;
    track.codec = nullptr;
    track.state = StreamState();
}

bool FFmpegDecoder::openSubtitleTrack(int streamIndex) {
    AVStream *stream = formatCtx->streams[streamIndex];
    const AVCodec *codec = avcodec_find_decoder(stream->codecpar->codec_id);
    AVCodecContext *ctx = codec ? avcodec_alloc_context3(codec) : nullptr;
    if (!ctx) {
        return false;
    }
    int ret = avcodec_parameters_to_context(ctx, stream->codecpar);
    if (ret >= 0) {
        // 解码器用它把时间戳换算成微秒
        ctx->pkt_timebase = stream->time_base;
        ret = avcodec_open2(ctx, codec, nullptr);
    }
    if (ret < 0) {
        LOGE(TAG, "open subtitle stream %d failed, err = %s", streamIndex, av_err2str(ret));
        avcodec_free_context(&ctx);
        return false;
    }
    subtitleTrack.codecCtx = ctx;
    subtitleTrack.streamIndex = streamIndex;
    stream->discard = AVDISCARD_DEFAULT;
    return true;
}

void FFmpegDecoder::closeSubtitleTrack() {
    if (formatCtx && subtitleTrack.streamIndex >= 0) {
        formatCtx->streams[subtitleTrack.streamIndex]->discard = AVDISCARD_ALL;
    }
    flushSubtitleTrack();
    avcodec_free_context(&subtitleTrack.codecCtx);
    subtitleTrack.streamIndex = -1;
}

void FFmpegDecoder::flushSubtitleTrack() {
    subtitleTrack.frameQueue.clearAndDrain([](SubtitleFrame *frame) { delete frame; });
    if (subtitleTrack.codecCtx) {
        avcodec_flush_buffers(subtitleTrack.codecCtx);
    }
}

bool FFmpegDecoder::selectSubtitleStream(int streamIndex) {
    if (!formatCtx) {
        return false;
    }
    const bool exists = subtitleStreamMap.count(streamIndex) > 0;
    if (exists ? subtitleTrack.streamIndex == streamIndex : subtitleTrack.streamIndex < 0) {
        return true;
    }

    waitSeekFinished();
    lock_guard<mutex> lock(workerLock);
    stopWorkersLocked();
    closeSubtitleTrack();
    const bool success = !exists || openSubtitleTrack(streamIndex);
    if (playRequested) {
        startWorkersLocked();
    }
    return success;
}

bool FFmpegDecoder::selectStream(Track &track, map<int, StreamInfo> &streams, int streamIndex) {
    if (!formatCtx) {
        return false;
    }
    auto it = streams.find(streamIndex);
    if (it == streams.end() ? !track.isActive() : track.state.streamIndex == streamIndex) {
        return true;
    }

    waitSeekFinished();
    lock_guard<mutex> lock(workerLock);
    stopWorkersLocked();
    closeTrack(track);

    bool success = true;
    if (it != streams.end()) {
        success = &track == &audioTrack ? openAudioTrack(it->second) : openVideoTrack(it->second);
    }
    if (playRequested) {
        startWorkersLocked();
    }
    return success;
}

bool FFmpegDecoder::selectAudioStream(int streamIndex) {
    return selectStream(audioTrack, audioStreamMap, streamIndex);
}

bool FFmpegDecoder::selectVideoStream(int streamIndex) {
    return selectStream(videoTrack, videoStreamMap, streamIndex);
}

// endregion

// region play control

void FFmpegDecoder::play() {
    lock_guard<mutex> lock(workerLock);
    if (!formatCtx) {
        return;
    }
    playRequested = true;
    // 正在seek时，由seek线程在完成后启动
    if (!seekingFlag) {
        startWorkersLocked();
    }
}

void FFmpegDecoder::pause() {
    lock_guard<mutex> lock(workerLock);
    playRequested = false;
    if (!seekingFlag) {
        stopWorkersLocked();
    }
}

void FFmpegDecoder::seek(int64_t ptsUS, bool accurate) {
    {
        lock_guard<mutex> lock(seekLock);
        if (!seekThread) {
            return;
        }
        seekTargetUS = ptsUS;
        seekAccurate = accurate;
        seekPending = true;
        seekingFlag = true;
    }
    seekCond.notify_all();
}

bool FFmpegDecoder::isPlaying() const {
    return playRequested;
}

bool FFmpegDecoder::isSeeking() const {
    return seekingFlag;
}

void FFmpegDecoder::waitSeekFinished() {
    unique_lock<mutex> lock(seekLock);
    seekCond.wait(lock, [this] { return !seekingFlag || stopSeekFlag; });
}

void FFmpegDecoder::startWorkersLocked() {
    if (!readStreamThread && !readFinished) {
        stopReadFlag = false;
        readStreamThread = new thread(&FFmpegDecoder::readStreamLoop, this);
    }
    for (Track *track : {&audioTrack, &videoTrack}) {
        if (track->isActive() && !track->decodeThread) {
            track->stopFlag = false;
            track->decodeThread = new thread(&FFmpegDecoder::decodeLoop, this, ref(*track));
        }
    }
}

void FFmpegDecoder::stopWorkersLocked() {
    stopReadTimeUS = getSteadyClockMicros();
    stopReadFlag = true;
    audioTrack.stopFlag = true;
    videoTrack.stopFlag = true;
    for (thread **t : {&videoTrack.decodeThread, &audioTrack.decodeThread, &readStreamThread}) {
        if (*t) {
            (*t)->join();
            delete *t;
            *t = nullptr;
        }
    }
}

// endregion

// region seek

void FFmpegDecoder::startSeekThread() {
    lock_guard<mutex> lock(seekLock);
    if (seekThread) {
        return;
    }
    stopSeekFlag = false;
    seekPending = false;
    seekThread = new thread(&FFmpegDecoder::seekLoop, this);
}

void FFmpegDecoder::stopSeekThread() {
    thread *t;
    {
        lock_guard<mutex> lock(seekLock);
        t = seekThread;
        seekThread = nullptr;
        stopSeekFlag = true;
    }
    seekCond.notify_all();
    if (t) {
        t->join();
        delete t;
    }
}

void FFmpegDecoder::seekLoop() {
    while (true) {
        int64_t target;
        bool accurate;
        {
            unique_lock<mutex> lock(seekLock);
            seekCond.wait(lock, [this] { return seekPending || stopSeekFlag; });
            if (stopSeekFlag) {
                return;
            }
            seekPending = false;
            target = seekTargetUS;
            accurate = seekAccurate;
        }
        doSeek(target, accurate);

        bool finished;
        {
            lock_guard<mutex> workerGuard(workerLock);
            {
                lock_guard<mutex> lock(seekLock);
                finished = !seekPending && !stopSeekFlag;
                if (finished) {
                    seekingFlag = false;
                }
            }
            if (finished && playRequested) {
                startWorkersLocked();
            }
        }
        if (finished) {
            seekCond.notify_all();
            if (decoderCallback) {
                decoderCallback->onSeekStateChanged(false);
            }
        }
    }
}

void FFmpegDecoder::doSeek(int64_t posUS, bool accurate) {
    LOGD(TAG, "seek to %.3f s, accurate = %d", posUS / 1000000.0, accurate);
    {
        lock_guard<mutex> lock(workerLock);
        stopWorkersLocked();
    }
    subtitleTrack.serial++;
    // 此时seekingFlag已经置位，requireAudio/requireVideo不会再返回新的帧
    if (decoderCallback) {
        decoderCallback->onSeekStateChanged(true);
    }

    flushTrack(audioTrack);
    flushTrack(videoTrack);
    flushSubtitleTrack();
    readFinished = false;
    stopReadFlag = false;

    const Track &track = videoTrack.isActive() ? videoTrack : audioTrack;
    if (!track.isActive()) {
        return;
    }
    int64_t pts = av_rescale_q(posUS, TIME_BASE_MICRO_SECOND, track.state.timeBase);
    int ret = avformat_seek_file(formatCtx, track.state.streamIndex, INT64_MIN, pts, pts, AVSEEK_FLAG_BACKWARD);
    if (ret < 0) {
        // 目标位置之前没有关键帧（例如起始时间戳大于0的ts文件seek到0），放宽到之后最近的关键帧
        ret = avformat_seek_file(formatCtx, track.state.streamIndex, INT64_MIN, pts, INT64_MAX, 0);
    }
    if (ret < 0) {
        LOGE(TAG, "seek failed, err = %s", av_err2str(ret));
        return;
    }
    if (accurate) {
        for (Track *t : {&audioTrack, &videoTrack}) {
            if (t->isActive()) {
                t->dropBeforePts = av_rescale_q(posUS, TIME_BASE_MICRO_SECOND, t->state.timeBase);
            }
        }
    }
}

// endregion

// region read & decode

bool FFmpegDecoder::canEnqueuePacket() {
    // 只要有一路还缺数据就继续读，避免交织不均匀的文件饿死其中一路。没有启用的那一路不参与判断
    return (audioTrack.needsPackets() && audioTrack.packetQueue.getSize() < MAX_PACKET_COUNT) ||
           (videoTrack.needsPackets() && videoTrack.packetQueue.getSize() < MAX_PACKET_COUNT);
}

void FFmpegDecoder::enqueueEOS() {
    for (Track *track : {&audioTrack, &videoTrack}) {
        if (track->needsPackets()) {
            auto *eos = new PacketWrapper(nullptr, FLAG_EOS);
            track->packetQueue.push(eos);
        }
    }
    readFinished = true;
}

void FFmpegDecoder::readStreamLoop() {
    LOGD(TAG, "read loop start");
    int continuousError = 0;
    while (!stopReadFlag) {
        if (!canEnqueuePacket()) {
            sleepMS(5);
            continue;
        }

        AVPacket *packet = av_packet_alloc();
        if (!packet) {
            LOGE(TAG, "av_packet_alloc failed");
            break;
        }
        int ret = av_read_frame(formatCtx, packet);

        if (ret >= 0) {
            continuousError = 0;
            if (packet->stream_index == subtitleTrack.streamIndex) {
                decodeSubtitle(packet);
                av_packet_free(&packet);
                continue;
            }
            Track *track = nullptr;
            if (packet->stream_index == audioTrack.state.streamIndex) {
                track = &audioTrack;
            } else if (packet->stream_index == videoTrack.state.streamIndex) {
                track = &videoTrack;
            }
            if (!track || track->failed) {
                av_packet_free(&packet);
                continue;
            }
            packet->time_base = track->state.timeBase;
            if (packet->pts == AV_NOPTS_VALUE) {
                packet->pts = packet->dts;
            }
            auto *wrapper = new PacketWrapper(packet);
            track->packetQueue.push(wrapper);
            continue;
        }

        av_packet_free(&packet);
        if (ret == AVERROR_EOF) {
            LOGD(TAG, "read loop: EOF");
            enqueueEOS();
            break;
        }
        if (ret == AVERROR_EXIT) {
            // 因为暂停而被打断，清除AVIO的错误状态，恢复播放时才能继续读
            if (formatCtx->pb) {
                formatCtx->pb->error = 0;
                formatCtx->pb->eof_reached = 0;
            }
            break;
        }
        if (ret != AVERROR(EAGAIN) && ++continuousError >= MAX_CONTINUOUS_READ_ERROR) {
            LOGE(TAG, "read loop: too many errors, treat as EOF, err = %s", av_err2str(ret));
            enqueueEOS();
            break;
        }
        sleepMS(10);
    }
    LOGD(TAG, "read loop exit");
}

void FFmpegDecoder::decodeSubtitle(const AVPacket *packet) {
    AVSubtitle subtitle = {};
    int gotSubtitle = 0;
    const int ret = avcodec_decode_subtitle2(subtitleTrack.codecCtx, &subtitle, &gotSubtitle, packet);
    if (ret < 0) {
        LOGW(TAG, "decode subtitle failed, err = %s", av_err2str(ret));
        return;
    }
    if (!gotSubtitle) {
        return;
    }

    const AVRational timeBase = subtitleTrack.codecCtx->pkt_timebase;
    auto *frame = new SubtitleFrame();
    frame->serial = subtitleTrack.serial;
    if (subtitle.pts != AV_NOPTS_VALUE) {
        frame->ptsUS = subtitle.pts;
    } else if (packet->dts != AV_NOPTS_VALUE) {
        frame->ptsUS = av_rescale_q(packet->dts, timeBase, TIME_BASE_MICRO_SECOND);
    }
    frame->ptsUS += (int64_t) subtitle.start_display_time * 1000;
    // PGS没有结束时间，解码器给出的是UINT32_MAX
    if (subtitle.end_display_time != UINT32_MAX && subtitle.end_display_time > subtitle.start_display_time) {
        frame->durationUS = (int64_t) (subtitle.end_display_time - subtitle.start_display_time) * 1000;
    } else if (packet->duration > 0) {
        frame->durationUS = av_rescale_q(packet->duration, timeBase, TIME_BASE_MICRO_SECOND);
    }

    frame->canvasWidth = subtitleTrack.codecCtx->width;
    frame->canvasHeight = subtitleTrack.codecCtx->height;
    for (unsigned i = 0; i < subtitle.num_rects; i++) {
        const AVSubtitleRect *rect = subtitle.rects[i];
        SubtitleBitmap bitmap;
        if (rect->type == SUBTITLE_BITMAP) {
            if (copySubtitleBitmap(rect, bitmap)) {
                frame->bitmaps.push_back(std::move(bitmap));
            }
        } else if (rect->ass) {
            frame->events.emplace_back(rect->ass);
        }
    }
    avsubtitle_free(&subtitle);

    while (subtitleTrack.frameQueue.getSize() >= MAX_SUBTITLE_FRAME_COUNT) {
        auto oldest = subtitleTrack.frameQueue.pop();
        if (!oldest.has_value()) {
            break;
        }
        delete oldest.value();
    }
    subtitleTrack.frameQueue.push(frame);
}

void FFmpegDecoder::fixFrameTimestamp(Track &track, AVFrame *frame) const {
    frame->time_base = track.state.timeBase;
    if (frame->pts == AV_NOPTS_VALUE) {
        frame->pts = frame->best_effort_timestamp;
    }
    if (frame->pts == AV_NOPTS_VALUE) {
        frame->pts = track.nextPts != AV_NOPTS_VALUE ? track.nextPts : 0;
    }

    int64_t durationUS = 0;
    if (frame->nb_samples > 0 && frame->sample_rate > 0) {
        durationUS = av_rescale(frame->nb_samples, 1000000, frame->sample_rate);
    } else if (track.state.fps > 0) {
        durationUS = (int64_t) (1000000 / track.state.fps);
    }
    track.nextPts = frame->pts + av_rescale_q(durationUS, TIME_BASE_MICRO_SECOND, track.state.timeBase);
}

void FFmpegDecoder::decodeLoop(Track &track) {
    LOGD(TAG, "%s decode loop start", track.name);
    int fatalErrorCount = 0;
    bool finished = track.failed;
    while (!track.stopFlag && !finished) {
        if (!track.inflightPacket) {
            auto opt = track.packetQueue.pop();
            if (!opt.has_value()) {
                sleepMS(5);
                continue;
            }
            track.inflightPacket = opt.value();
        }

        // packet为空时，相当于通知解码器排空内部缓存，排空后receiveFrame返回AVERROR_EOF。
        // 排空过程可能被暂停打断，所以EOS packet要保留到排空完成，重复发送只会返回AVERROR_EOF。
        const bool draining = (track.inflightPacket->flags & FLAG_EOS) != 0;
        int sendRet = track.codec->sendPacket(track.inflightPacket->packet);
        if (sendRet != AVERROR(EAGAIN) && !draining) {
            if (sendRet < 0) {
                // 丢掉坏包继续，不能因为一个包出错就停止播放
                if (fatalErrorCount == 0) {
                    LOGW(TAG, "%s send packet failed, drop it, err = %s", track.name, av_err2str(sendRet));
                }
            }
            delete track.inflightPacket;
            track.inflightPacket = nullptr;
        }

        int frameCount = 0;
        while (!track.stopFlag) {
            if (track.frameQueue.getSize() >= track.maxFrameCount) {
                sleepMS(5);
                continue;
            }
            AVFrame *frame = av_frame_alloc();
            int ret = track.codec->receiveFrame(frame);
            if (ret == 0) {
                fatalErrorCount = 0;
                fixFrameTimestamp(track, frame);
                if (track.dropBeforePts != AV_NOPTS_VALUE) {
                    // nextPts就是这一帧结束的时间。覆盖目标位置的那一帧要保留
                    if (track.nextPts <= track.dropBeforePts) {
                        av_frame_free(&frame);
                        frameCount++;
                        continue;
                    }
                    track.dropBeforePts = AV_NOPTS_VALUE;
                }
                auto *wrapper = new FrameWrapper(frame);
                track.frameQueue.push(wrapper);
                frameCount++;
                continue;
            }
            av_frame_free(&frame);
            if (ret == AVERROR(EAGAIN)) {
                break;
            }
            if (ret != AVERROR_EOF && fatalErrorCount == 0) {
                LOGW(TAG, "%s receive frame failed, err = %s", track.name, av_err2str(ret));
            }
            if (ret == AVERROR_EXTERNAL && ++fatalErrorCount >= MAX_CONTINUOUS_DECODE_ERROR) {
                // 解码器已经不可用。如果继续，会把数据全部空转丢掉，读线程也会跟着一直读到文件末尾
                LOGE(TAG, "%s decoder is dead, stop decoding", track.name);
                track.failed = true;
            }
            finished = draining || track.failed;
            break;
        }

        if (finished) {
            LOGD(TAG, "%s decode loop: EOS", track.name);
            delete track.inflightPacket;
            track.inflightPacket = nullptr;
            auto *eos = new FrameWrapper(nullptr, FLAG_EOS);
            track.frameQueue.push(eos);
        } else if (sendRet == AVERROR(EAGAIN) && frameCount == 0) {
            sleepMS(2);
        }
    }
    LOGD(TAG, "%s decode loop exit", track.name);
}

FrameWrapper *FFmpegDecoder::popFrame(Track &track) {
    auto opt = track.frameQueue.pop();
    return opt.has_value() ? opt.value() : nullptr;
}

FrameWrapper *FFmpegDecoder::requireAudio() {
    return seekingFlag ? nullptr : popFrame(audioTrack);
}

FrameWrapper *FFmpegDecoder::requireVideo() {
    return seekingFlag ? nullptr : popFrame(videoTrack);
}

SubtitleFrame *FFmpegDecoder::requireSubtitle() {
    if (seekingFlag) {
        return nullptr;
    }
    auto opt = subtitleTrack.frameQueue.pop();
    return opt.has_value() ? opt.value() : nullptr;
}

// endregion

// region getter & setter

int64_t FFmpegDecoder::getDurationUS() const { return durationUS; }

void FFmpegDecoder::setAudioStreamCallback(IAudioStreamCallback *callback) { audioStreamCallback = callback; }

void FFmpegDecoder::setVideoStreamCallback(IVideoStreamCallback *callback) { videoStreamCallback = callback; }

void FFmpegDecoder::setDecoderCallback(IFFmpegDecoderCallback *callback) { decoderCallback = callback; }

vector<AudioStreamInfo> FFmpegDecoder::getAudioStreamsInfo() const {
    vector<AudioStreamInfo> out;
    for (const auto &kv : audioStreamMap) {
        out.push_back(toAudioStreamInfo(kv.second));
    }
    return out;
}

vector<VideoStreamInfo> FFmpegDecoder::getVideoStreamsInfo() const {
    vector<VideoStreamInfo> out;
    for (const auto &kv : videoStreamMap) {
        out.push_back(toVideoStreamInfo(kv.second));
    }
    return out;
}

vector<SubtitleStreamInfo> FFmpegDecoder::getSubtitleStreamsInfo() const {
    vector<SubtitleStreamInfo> out;
    for (const auto &kv : subtitleStreamMap) {
        out.push_back(toSubtitleStreamInfo(kv.second));
    }
    return out;
}

bool FFmpegDecoder::getSubtitleConfig(SubtitleConfig &config) const {
    const AVCodecContext *ctx = subtitleTrack.codecCtx;
    if (!ctx) {
        return false;
    }
    config = SubtitleConfig();
    const AVCodecDescriptor *descriptor = avcodec_descriptor_get(ctx->codec_id);
    if (descriptor && (descriptor->props & AV_CODEC_PROP_BITMAP_SUB)) {
        config.type = SubtitleType::BITMAP;
        return true;
    }
    config.type = ctx->codec_id == AV_CODEC_ID_ASS || ctx->codec_id == AV_CODEC_ID_SSA ? SubtitleType::ASS
                                                                                       : SubtitleType::TEXT;
    if (ctx->subtitle_header && ctx->subtitle_header_size > 0) {
        config.header.assign((const char *) ctx->subtitle_header, ctx->subtitle_header_size);
    }
    for (unsigned i = 0; i < formatCtx->nb_streams; i++) {
        const AVStream *stream = formatCtx->streams[i];
        if (isFontAttachment(stream)) {
            const AVDictionaryEntry *name = av_dict_get(stream->metadata, "filename", nullptr, 0);
            config.fonts.push_back({name ? name->value : "", stream->codecpar->extradata,
                                    (size_t) stream->codecpar->extradata_size});
        }
    }
    return true;
}

int FFmpegDecoder::getSubtitleSerial() const { return subtitleTrack.serial; }

int FFmpegDecoder::getCurrentSubtitleStreamIndex() const { return subtitleTrack.streamIndex; }

int FFmpegDecoder::getCurrentVideoStreamIndex() const { return videoTrack.state.streamIndex; }

int FFmpegDecoder::getCurrentAudioStreamIndex() const { return audioTrack.state.streamIndex; }

// endregion
