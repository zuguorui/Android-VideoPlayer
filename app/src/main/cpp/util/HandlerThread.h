//
// Created by zu on 2024/8/3.
//

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <list>
#include <mutex>
#include <optional>
#include <thread>

typedef std::function<void(void)> Runnable;

/// 单线程消息队列，按时间顺序执行。析构时不再执行尚未到期的消息。
class HandlerThread {
public:
    HandlerThread();
    ~HandlerThread();

    void post(Runnable &&runnable);

    template<class Rep, class Period>
    void postDelayed(Runnable &&runnable, const std::chrono::duration<Rep, Period> &delay) {
        postAtTime(std::move(runnable), std::chrono::steady_clock::now() + delay);
    }

    void postAtTime(Runnable &&runnable, std::chrono::steady_clock::time_point timePoint);

    void removeAll(Runnable &&runnable);

    void clear();

private:
    struct Message {
        std::chrono::steady_clock::time_point runAtTime;
        Runnable runnable;
    };

    std::mutex startStopMu;

    /// 保护messageQueue和stopFlag
    std::mutex listMu;
    std::condition_variable queueCond;
    bool stopFlag = false;
    std::list<Message> messageQueue;

    std::thread *messageThread = nullptr;

    void startMessageThread();

    void stopMessageThread();

    void messageLoop();
};
