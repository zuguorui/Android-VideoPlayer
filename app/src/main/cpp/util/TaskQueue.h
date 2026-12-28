#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

/**
 * 串行任务队列：在一个独立的线程里，按投递的顺序逐个执行任务。
 *
 * 析构时会等正在执行的任务结束，还没有执行的任务直接丢弃。
 * 不拦截任务抛出的异常，会直接崩溃，以便发现问题。
 */
class TaskQueue {
public:
    TaskQueue();
    ~TaskQueue();
    TaskQueue(const TaskQueue &) = delete;
    TaskQueue &operator=(const TaskQueue &) = delete;

    /// 可以在任意线程调用，包括在任务里。队列已经停止，或者任务为空时返回false
    bool post(std::function<void()> task);

private:
    /// 由队列和线程共同持有。这样在任务里销毁队列时，线程仍然可以安全退出
    struct State {
        std::mutex mutex;
        std::condition_variable cond;
        std::deque<std::function<void()>> tasks;
        bool stopped = false;
    };

    std::shared_ptr<State> state;
    /// 依赖state，必须在它之后声明
    std::thread worker;

    static void run(State &state);
};
