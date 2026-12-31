#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "ass/ass.h"
#include "model/SubtitleConfig.h"
#include "model/SubtitleFrame.h"
#include "subtitle/SubtitleOverlay.h"

/**
 * 字幕渲染。在单独的线程里取字幕、排版、生成图集，视频渲染线程只取现成的结果。
 *
 * start和stop由同一个控制方调用，其他方法线程安全。
 */
class SubtitleRenderer {
public:
    struct Callback {
        void *userData = nullptr;
        /// 取下一条字幕，返回的对象归调用者所有，没有时返回空。在字幕线程调用
        SubtitleFrame *(*requireSubtitle)(void *userData) = nullptr;
    };

    SubtitleRenderer() = default;
    ~SubtitleRenderer();
    SubtitleRenderer(const SubtitleRenderer &) = delete;
    SubtitleRenderer &operator=(const SubtitleRenderer &) = delete;

    /// fontconfig的配置文件，下一次start时生效
    void setFontConfig(const std::string &path);

    /// 旋转之后的视频尺寸
    void setVideoSize(int width, int height);

    void start(const SubtitleConfig &config, const Callback &callback);
    /// 返回后不会再调用callback，字幕立即消失
    void stop();

    /// seek时调用。serial之前的图像字幕都作废
    void flush(int serial);

    /**
     * 取当前应该叠加的字幕，没有时返回空。不会等待渲染。
     *
     * 返回的是上一次请求的结果，同时按推算的下一帧时间开始渲染，所以每帧都要调用。
     * @param width 视频画面显示区域的大小
     */
    std::shared_ptr<const SubtitleOverlay> getOverlay(int64_t ptsUS, int width, int height);

private:
    struct Request {
        int64_t ptsUS = 0;
        int width = 0;
        int height = 0;
    };

    std::string fontConfigPath;
    SubtitleConfig config;
    Callback callback;
    std::thread *renderThread = nullptr;

    /// 保护以下成员
    std::mutex mutex;
    std::condition_variable cond;
    bool stopFlag = false;
    bool active = false;
    bool hasRequest = false;
    Request request;
    int64_t lastPtsUS = 0;
    int videoWidth = 0;
    int videoHeight = 0;
    int minSerial = 0;
    std::shared_ptr<const SubtitleOverlay> current;

    // 以下只在字幕线程访问
    ASS_Library *library = nullptr;
    ASS_Renderer *renderer = nullptr;
    ASS_Track *track = nullptr;
    int renderedWidth = 0;
    int renderedHeight = 0;
    /// 已经收到的文本字幕，用来去重
    std::unordered_set<std::string> knownTexts;
    std::map<int64_t, std::unique_ptr<SubtitleFrame>> bitmapFrames;
    int bitmapSerial = 0;
    const SubtitleFrame *renderedBitmap = nullptr;

    void renderLoop();
    bool initAss();
    void releaseAss();
    void applyTextStyle();

    void takeFrames(int serial);
    void addEvents(const SubtitleFrame &frame);
    void clearBitmaps();

    /// 画面和上次相同时返回false，此时不修改overlay
    bool renderAss(const Request &req, int storageWidth, int storageHeight,
                   std::shared_ptr<const SubtitleOverlay> &overlay);
    bool renderBitmap(const Request &req, int storageWidth, int storageHeight,
                      std::shared_ptr<const SubtitleOverlay> &overlay);
};
