#include "VsyncSource.h"

#include <algorithm>
#include <future>
#include <thread>

using namespace std;

/// 超出这个范围的间隔不是正常的刷新周期，例如画面更新很少时系统会降低回调的频率
static constexpr int64_t MIN_PERIOD_NS = 3 * 1000 * 1000;
static constexpr int64_t MAX_PERIOD_NS = 35 * 1000 * 1000;

VsyncSource &VsyncSource::instance() {
    // 线程常驻，所以实例也不销毁
    static auto *source = new VsyncSource();
    return *source;
}

VsyncSource::VsyncSource() {
    promise<void> started;
    thread([this, &started] {
        looper = ALooper_prepare(0);
        ALooper_acquire(looper);
        choreographer = AChoreographer_getInstance();
        started.set_value();
        loop();
    }).detach();
    started.get_future().wait();
}

void VsyncSource::addListener(IVsyncListener *listener) {
    {
        lock_guard<std::mutex> lock(mutex);
        listeners.insert(listener);
    }
    ALooper_wake(looper);
}

void VsyncSource::removeListener(IVsyncListener *listener) {
    lock_guard<std::mutex> lock(mutex);
    listeners.erase(listener);
}

void VsyncSource::loop() {
    while (true) {
        bool needed;
        {
            lock_guard<std::mutex> lock(mutex);
            needed = !listeners.empty();
        }
        if (needed && !requested) {
            requested = true;
            AChoreographer_postFrameCallback(choreographer, onFrame, this);
        }
        // vsync回调在这里面执行。被wake或者处理完回调后返回
        ALooper_pollOnce(-1, nullptr, nullptr, nullptr);
    }
}

void VsyncSource::updatePeriod(int64_t frameTimeNS) {
    const int64_t interval = frameTimeNS - lastFrameTimeNS;
    lastFrameTimeNS = frameTimeNS;
    if (interval < MIN_PERIOD_NS || interval > MAX_PERIOD_NS) {
        return;
    }
    intervalsNS[intervalIndex] = interval;
    intervalIndex = (intervalIndex + 1) % INTERVAL_COUNT;
    int64_t smallest = interval;
    for (int64_t value : intervalsNS) {
        if (value > 0) {
            smallest = min(smallest, value);
        }
    }
    periodNS = smallest;
}

void VsyncSource::onFrame(long frameTimeNanos, void *data) {
    auto *self = static_cast<VsyncSource *>(data);
    self->requested = false;
    self->updatePeriod(frameTimeNanos);
    lock_guard<std::mutex> lock(self->mutex);
    for (IVsyncListener *listener : self->listeners) {
        listener->onVsync(frameTimeNanos, self->periodNS);
    }
}
