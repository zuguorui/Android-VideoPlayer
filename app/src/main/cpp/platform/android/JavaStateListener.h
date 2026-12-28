//
// Created by incus-pc-2 on 2019/12/28.
//

#pragma once

#include <jni.h>

#include "interface/IPlayCallback.h"

/// 把播放器的回调转发给Kotlin层的PlayListener
class JavaStateListener : public IPlayCallback {
public:
    JavaStateListener(JNIEnv *env, jobject listener);
    ~JavaStateListener() override;
    JavaStateListener(const JavaStateListener &) = delete;
    JavaStateListener &operator=(const JavaStateListener &) = delete;

    void onOpenFailed(int code, const char *message) override {}
    void onOpenSucceed() override {}
    void onProgressChanged(int64_t positionMS) override;
    void onPlayStateChanged(bool playing) override;
    void onSeekStateChanged(bool seeking) override;
    void onStreamChanged(int streamIndex) override {}
    void onClosed() override {}
    void onCompleted() override;

private:
    JavaVM *vm = nullptr;
    jobject listener = nullptr;
    jmethodID progressChangedMethod = nullptr;
    jmethodID playStateChangedMethod = nullptr;

    void notifyPlayState(int state);

    template<typename Action>
    void runWithEnv(Action &&action);
};
