//
//  Header.h
//  FFmpegPackage
//
//  Created by zu on 2025/12/8.
//

#ifndef _THREAD_SAFE_QUEUE_H_
#define _THREAD_SAFE_QUEUE_H_

#include <cstdlib>
#include <memory>
#include <atomic>
#include <functional>
#include <mutex>
#include <optional>

template <typename T>
class ThreadSafeQueue {
public:
    ThreadSafeQueue(ThreadSafeQueue &a) = delete;
    ThreadSafeQueue(ThreadSafeQueue &&a) = delete;
    
    ThreadSafeQueue() {
        Node* dummy = new Node();
        head.store(dummy, std::memory_order_relaxed);
        tail.store(dummy, std::memory_order_relaxed);
        size.store(0);
    }
    
    int32_t getSize() {
        return size.load(std::memory_order_relaxed);
    }
    
    bool isEmpty() {
        return getSize() == 0;
    }
    
    void push(T&& t) {
        Node* node = new Node(std::forward<T>(t));

        std::unique_lock<std::mutex> lock(pushLock);

        Node* oldTail = tail.load(std::memory_order_relaxed);
        oldTail->next.store(node, std::memory_order_release);
        tail.store(node, std::memory_order_release);
        size.fetch_add(1, std::memory_order_relaxed);
    }

    void push(T t) {
        Node* node = new Node(std::forward<T>(t));

        std::unique_lock<std::mutex> lock(pushLock);

        Node* oldTail = tail.load(std::memory_order_relaxed);
        oldTail->next.store(node, std::memory_order_release);
        tail.store(node, std::memory_order_release);
        size.fetch_add(1, std::memory_order_relaxed);
    }

    std::optional<T> peek() {
        std::unique_lock<std::mutex> lock(popLock);

        Node* h = head.load(std::memory_order_acquire);
        Node* t = tail.load(std::memory_order_acquire);

        if (h == t) {
            return std::nullopt;
        }

        Node* next = h->next.load(std::memory_order_acquire);
        return next->data;
    }
    
    std::optional<T> pop() {
        std::unique_lock<std::mutex> lock(popLock);

        Node* h = head.load(std::memory_order_acquire);
        Node* t = tail.load(std::memory_order_acquire);

        if (h == t) {
            return std::nullopt;
        }

        Node* next = h->next.load(std::memory_order_acquire);

        head.store(next, std::memory_order_release);
        size.fetch_sub(1, std::memory_order_relaxed);

        auto result = std::move(next->data);
        delete h;
        return result;
    }

    /// 同时持有 push/pop 两锁，同步清空；对每个元素调用 releaser（可传空）后释放节点。
    /// 返回是否曾非空并已完成清空。
    bool clearAndDrain(std::function<void(T)> releaser) {
        std::unique_lock<std::mutex> pushGuard(pushLock);
        std::unique_lock<std::mutex> popGuard(popLock);

        Node* h = head.load(std::memory_order_acquire);
        Node* t = tail.load(std::memory_order_acquire);
        if (h == nullptr || h == t) {
            return false;
        }

        bool drained = false;
        Node* cur = h->next.load(std::memory_order_acquire);
        while (cur != nullptr) {
            Node* next = cur->next.load(std::memory_order_acquire);
            if (releaser && cur->data.has_value()) {
                releaser(std::move(*cur->data));
            }
            delete cur;
            cur = next;
            drained = true;
        }

        h->next.store(nullptr, std::memory_order_release);
        tail.store(h, std::memory_order_release);
        size.store(0, std::memory_order_relaxed);
        return drained;
    }

private:
    struct Node {
        std::atomic<Node*> next{ nullptr };
        std::optional<T> data = std::nullopt;
        
        Node() = default;
        Node(const T& t) : data(t) {}
        Node(T&& t) : data(std::move(t)) {}
    };
    
    std::atomic<Node*> head;
    std::atomic<Node*> tail;
    
    std::mutex pushLock;
    std::mutex popLock;
    
    std::atomic_int32_t size;
};

#endif /* _THREAD_SAFE_QUEUE_H_ */
