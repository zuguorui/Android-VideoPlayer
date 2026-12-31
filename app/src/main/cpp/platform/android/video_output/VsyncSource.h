#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <set>

#include <android/choreographer.h>
#include <android/looper.h>

class IVsyncListener {
public:
    virtual ~IVsyncListener() = default;
    /**
     * 在vsync线程调用，不能做耗时操作，也不能在里面增删listener。
     * @param timeNS 这次vsync的时间，和steady_clock是同一个时钟
     * @param periodNS 屏幕当前的刷新周期
     */
    virtual void onVsync(int64_t timeNS, int64_t periodNS) = 0;
};

/**
 * 进程内共用的vsync信号源。
 *
 * AChoreographer与线程绑定，并且没有销毁接口，如果每个渲染线程各建一个，线程退出后它占用的fd不会释放。
 * 所以只在一个常驻线程里创建一次。没有listener时不会请求vsync，没有额外开销。
 */
class VsyncSource {
public:
    static VsyncSource &instance();

    void addListener(IVsyncListener *listener);

    /// 返回后不会再调用listener
    void removeListener(IVsyncListener *listener);

private:
    std::mutex mutex;
    std::set<IVsyncListener *> listeners;

    ALooper *looper = nullptr;

    // 以下只在vsync线程访问
    AChoreographer *choreographer = nullptr;
    bool requested = false;
    int64_t lastFrameTimeNS = 0;
    /// 最近几次回调的间隔，取最小值作为刷新周期，偶尔漏掉一次回调也不受影响
    static constexpr size_t INTERVAL_COUNT = 16;
    int64_t intervalsNS[INTERVAL_COUNT] = {};
    size_t intervalIndex = 0;
    /// 还没有测出来时先按60Hz处理
    int64_t periodNS = 16666667;

    VsyncSource();

    void loop();

    void updatePeriod(int64_t frameTimeNS);

    static void onFrame(long frameTimeNanos, void *data);
};
