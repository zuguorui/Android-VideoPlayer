#include "VsyncSource.h"

#include <future>
#include <thread>

using namespace std;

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

void VsyncSource::onFrame(long, void *data) {
    auto *self = static_cast<VsyncSource *>(data);
    self->requested = false;
    lock_guard<std::mutex> lock(self->mutex);
    for (IVsyncListener *listener : self->listeners) {
        listener->onVsync();
    }
}
