#pragma once

#include <mutex>
#include <set>

#include <android/choreographer.h>
#include <android/looper.h>

class IVsyncListener {
public:
    virtual ~IVsyncListener() = default;
    /// 在vsync线程调用，不能做耗时操作，也不能在里面增删listener
    virtual void onVsync() = 0;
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

    VsyncSource();

    void loop();

    static void onFrame(long frameTimeNanos, void *data);
};
