//
// Created by zu on 2024/8/3.
//

#include "HandlerThread.h"

using namespace std;

HandlerThread::HandlerThread() {
    startMessageThread();
}

HandlerThread::~HandlerThread() {
    stopMessageThread();
}

void HandlerThread::startMessageThread() {
    lock_guard<mutex> lock(startStopMu);
    if (messageThread != nullptr) {
        return;
    }
    stopFlag = false;
    messageThread = new thread(&HandlerThread::messageLoop, this);
}

void HandlerThread::stopMessageThread() {
    lock_guard<mutex> lock(startStopMu);
    if (messageThread == nullptr) {
        return;
    }
    {
        lock_guard<mutex> listLock(listMu);
        stopFlag = true;
    }
    queueCond.notify_all();
    messageThread->join();
    delete messageThread;
    messageThread = nullptr;
}

void HandlerThread::messageLoop() {
    unique_lock<mutex> listLock(listMu);
    while (!stopFlag) {
        // 判断和等待都在listMu的保护下进行，不会漏掉通知
        if (messageQueue.empty()) {
            queueCond.wait(listLock);
            continue;
        }
        auto runAtTime = messageQueue.front().runAtTime;
        if (runAtTime > chrono::steady_clock::now()) {
            // 等待期间可能插入更早的消息，醒来后重新取队首
            queueCond.wait_until(listLock, runAtTime);
            continue;
        }
        Message message = std::move(messageQueue.front());
        messageQueue.pop_front();
        listLock.unlock();
        message.runnable();
        listLock.lock();
    }
}

void HandlerThread::post(Runnable &&runnable) {
    postAtTime(std::move(runnable), chrono::steady_clock::now());
}

void HandlerThread::postAtTime(Runnable &&runnable, chrono::steady_clock::time_point timePoint) {
    {
        lock_guard<mutex> listLock(listMu);
        // 插入到第一个比它晚的消息之前，时间相同的保持先后顺序
        auto it = messageQueue.begin();
        while (it != messageQueue.end() && it->runAtTime <= timePoint) {
            it++;
        }
        messageQueue.insert(it, Message{timePoint, std::move(runnable)});
    }
    queueCond.notify_all();
}

void HandlerThread::removeAll(Runnable &&runnable) {
    lock_guard<mutex> listLock(listMu);
    messageQueue.remove_if([&](const Message &message) {
        return message.runnable.target_type() == runnable.target_type();
    });
}

void HandlerThread::clear() {
    lock_guard<mutex> listLock(listMu);
    messageQueue.clear();
}
