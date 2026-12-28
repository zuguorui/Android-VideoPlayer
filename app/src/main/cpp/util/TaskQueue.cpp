#include "TaskQueue.h"

#include <utility>

#if defined(OS_ANDROID)
#include <pthread.h>
#endif

using namespace std;

TaskQueue::TaskQueue() : state(make_shared<State>()), worker([s = state] { run(*s); }) {}

TaskQueue::~TaskQueue() {
    {
        lock_guard<mutex> lock(state->mutex);
        state->stopped = true;
    }
    state->cond.notify_one();
    if (worker.get_id() == this_thread::get_id()) {
        // 正在任务里销毁队列，线程不能等待自己。当前任务返回后线程会自行退出
        worker.detach();
    } else {
        worker.join();
    }
}

bool TaskQueue::post(function<void()> task) {
    if (!task) {
        return false;
    }
    {
        lock_guard<mutex> lock(state->mutex);
        if (state->stopped) {
            return false;
        }
        state->tasks.push_back(std::move(task));
    }
    state->cond.notify_one();
    return true;
}

void TaskQueue::run(State &state) {
#if defined(OS_ANDROID)
    pthread_setname_np(pthread_self(), "TaskQueue");
#endif
    // 任务必须在锁外执行和销毁：它捕获的对象析构时可能会再次调用post，持有锁就会死锁
    unique_lock<mutex> lock(state.mutex);
    while (true) {
        state.cond.wait(lock, [&] { return state.stopped || !state.tasks.empty(); });
        if (state.stopped) {
            auto dropped = std::move(state.tasks);
            lock.unlock();
            return;
        }
        {
            auto task = std::move(state.tasks.front());
            state.tasks.pop_front();
            lock.unlock();
            task();
        }
        lock.lock();
    }
}
