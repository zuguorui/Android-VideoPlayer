#include <jni.h>
#include <string>

#include <android/native_window_jni.h>

#include "platform/android/JavaStateListener.h"

#include "PlayerCore.h"
#include "platform/Log.h"

using namespace std;

#define TAG "native_lib"

/// 一个Kotlin层的VideoPlayer对应一个实例，指针作为句柄交给Kotlin层保存
struct NativePlayer {
    PlayerCore core;
    JavaStateListener *listener = nullptr;
    ANativeWindow *window = nullptr;

    ~NativePlayer() {
        core.setPlayCallback(nullptr);
        core.close();
        delete listener;
        if (window != nullptr) {
            ANativeWindow_release(window);
        }
    }
};

/// Kotlin层保证句柄有效，释放后不会再传进来
static NativePlayer *fromHandle(jlong handle) {
    return reinterpret_cast<NativePlayer *>(handle);
}

extern "C" JNIEXPORT jlong JNICALL
Java_com_zu_videoplayer_VideoPlayer_nCreate(JNIEnv *env, jobject instance)
{
    auto *player = new NativePlayer();
    LOGD(TAG, "nCreate, player = %p", player);
    return reinterpret_cast<jlong>(player);
}

extern "C" JNIEXPORT void JNICALL
Java_com_zu_videoplayer_VideoPlayer_nDestroy(JNIEnv *env, jobject instance, jlong handle)
{
    LOGD(TAG, "nDestroy, player = %p", fromHandle(handle));
    delete fromHandle(handle);
}

extern "C" JNIEXPORT void JNICALL
Java_com_zu_videoplayer_VideoPlayer_nSetSurface(JNIEnv *env, jobject instance, jlong handle, jobject surface)
{
    NativePlayer *player = fromHandle(handle);
    ANativeWindow *oldWindow = player->window;
    player->window = ANativeWindow_fromSurface(env, surface);
    player->core.setSurface(player->window);
    // 正在使用旧window的视频输出有自己的引用，这里可以直接释放
    if (oldWindow != nullptr) {
        ANativeWindow_release(oldWindow);
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_zu_videoplayer_VideoPlayer_nSetSize(JNIEnv *env, jobject instance, jlong handle, jint width, jint height)
{
    fromHandle(handle)->core.setScreenSize(width, height);
}

extern "C" JNIEXPORT void JNICALL
Java_com_zu_videoplayer_VideoPlayer_nSetListener(JNIEnv *env, jobject instance, jlong handle, jobject listener)
{
    NativePlayer *player = fromHandle(handle);
    JavaStateListener *oldListener = player->listener;
    player->listener = listener != nullptr ? new JavaStateListener(env, listener) : nullptr;
    // 返回后不会再调用旧的listener，可以安全删除
    player->core.setPlayCallback(player->listener);
    delete oldListener;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_zu_videoplayer_VideoPlayer_nOpen(JNIEnv *env, jobject instance, jlong handle, jstring path)
{
    const char *pathChars = env->GetStringUTFChars(path, nullptr);
    if (pathChars == nullptr) {
        return false;
    }
    LOGD(TAG, "nOpen, player = %p", fromHandle(handle));
    bool result = fromHandle(handle)->core.open(FileDesc{FileType::LOCAL_FILE, pathChars});
    env->ReleaseStringUTFChars(path, pathChars);
    return result;
}

extern "C" JNIEXPORT void JNICALL
Java_com_zu_videoplayer_VideoPlayer_nStart(JNIEnv *env, jobject instance, jlong handle)
{
    LOGD(TAG, "nStart, player = %p", fromHandle(handle));
    fromHandle(handle)->core.play();
}

extern "C" JNIEXPORT void JNICALL
Java_com_zu_videoplayer_VideoPlayer_nPause(JNIEnv *env, jobject instance, jlong handle)
{
    LOGD(TAG, "nPause, player = %p", fromHandle(handle));
    fromHandle(handle)->core.pause();
}

extern "C" JNIEXPORT void JNICALL
Java_com_zu_videoplayer_VideoPlayer_nSeek(JNIEnv *env, jobject instance, jlong handle, jlong positionMS)
{
    fromHandle(handle)->core.seek(positionMS * 1000);
}

extern "C" JNIEXPORT jlong JNICALL
Java_com_zu_videoplayer_VideoPlayer_nGetDuration(JNIEnv *env, jobject instance, jlong handle)
{
    return fromHandle(handle)->core.getDurationUS() / 1000;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_zu_videoplayer_VideoPlayer_nIsPlaying(JNIEnv *env, jobject instance, jlong handle)
{
    return fromHandle(handle)->core.isPlaying();
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_zu_videoplayer_MainActivity_stringFromJNI(
        JNIEnv *env,
        jobject /* this */) {
    std::string hello = "Hello from C++";
    return env->NewStringUTF(hello.c_str());
}
