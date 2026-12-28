//
// Created by incus-pc-2 on 2019/12/28.
//

#include "JavaStateListener.h"

#include <pthread.h>

#include "platform/Log.h"

#define TAG "JavaStateListener"

// 与Kotlin层PlayListener里的定义一致
#define PLAY_STATE_START 0
#define PLAY_STATE_PAUSE 1
#define PLAY_STATE_COMPLETE 2
#define PLAY_STATE_SEEK_START 3
#define PLAY_STATE_SEEK_COMPLETE 4

/**
 * 要考虑到多线程调用回调，参考博客https://www.jianshu.com/p/e576c7e1c403
 * */
template<typename Action>
void JavaStateListener::runWithEnv(Action &&action) {
    if (!vm || !listener) {
        return;
    }
    JNIEnv *env = nullptr;
    bool needDetach = false;
    if (vm->GetEnv((void **) &env, JNI_VERSION_1_6) == JNI_EDETACHED) {
        // 不传名字的话，虚拟机会自动起一个，把线程原来的名字覆盖掉
        char name[16] = {};
        const bool hasName = pthread_getname_np(pthread_self(), name, sizeof(name)) == 0;
        JavaVMAttachArgs args{JNI_VERSION_1_6, name, nullptr};
        if (vm->AttachCurrentThread(&env, hasName ? &args : nullptr) != 0) {
            LOGE(TAG, "attach current thread failed");
            return;
        }
        needDetach = true;
    }
    action(env);
    if (needDetach) {
        vm->DetachCurrentThread();
    }
}

JavaStateListener::JavaStateListener(JNIEnv *env, jobject listener) {
    env->GetJavaVM(&vm);
    this->listener = env->NewGlobalRef(listener);
    jclass cls = env->GetObjectClass(listener);
    progressChangedMethod = env->GetMethodID(cls, "onProgressChanged", "(J)V");
    playStateChangedMethod = env->GetMethodID(cls, "onPlayStateChanged", "(I)V");
}

JavaStateListener::~JavaStateListener() {
    runWithEnv([this](JNIEnv *env) { env->DeleteGlobalRef(listener); });
}

void JavaStateListener::onProgressChanged(int64_t positionMS) {
    if (progressChangedMethod) {
        runWithEnv([=](JNIEnv *env) {
            env->CallVoidMethod(listener, progressChangedMethod, (jlong) positionMS);
        });
    }
}

void JavaStateListener::notifyPlayState(int state) {
    if (playStateChangedMethod) {
        runWithEnv([=](JNIEnv *env) {
            env->CallVoidMethod(listener, playStateChangedMethod, (jint) state);
        });
    }
}

void JavaStateListener::onPlayStateChanged(bool playing) {
    notifyPlayState(playing ? PLAY_STATE_START : PLAY_STATE_PAUSE);
}

void JavaStateListener::onSeekStateChanged(bool seeking) {
    notifyPlayState(seeking ? PLAY_STATE_SEEK_START : PLAY_STATE_SEEK_COMPLETE);
}

void JavaStateListener::onCompleted() {
    notifyPlayState(PLAY_STATE_COMPLETE);
}
