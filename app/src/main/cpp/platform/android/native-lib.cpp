#include <jni.h>
#include <string>
#include <vector>

#include <android/native_window_jni.h>

#include "platform/android/JavaStateListener.h"

#include "PlayerCore.h"
#include "platform/Log.h"
#include "platform/android/subtitle/FontConfig.h"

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
Java_com_zu_videoplayer_VideoPlayer_nCreate(JNIEnv *env, jobject instance, jstring cacheDir)
{
    auto *player = new NativePlayer();
    if (const char *dirChars = env->GetStringUTFChars(cacheDir, nullptr)) {
        player->core.setSubtitleFontConfig(prepareFontConfig(dirChars));
        env->ReleaseStringUTFChars(cacheDir, dirChars);
    }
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
    player->window = surface != nullptr ? ANativeWindow_fromSurface(env, surface) : nullptr;
    // 返回后不会再使用旧的window
    player->core.setSurface(player->window);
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

/// 文件里的文本不一定是合法的UTF-8，不能用NewStringUTF，交给Java的String去处理非法字符
static jstring toJavaString(JNIEnv *env, const std::string &text) {
    const auto length = static_cast<jsize>(text.size());
    jbyteArray bytes = env->NewByteArray(length);
    if (bytes == nullptr) {
        return nullptr;
    }
    env->SetByteArrayRegion(bytes, 0, length, reinterpret_cast<const jbyte *>(text.data()));
    jclass stringClass = env->FindClass("java/lang/String");
    jmethodID constructor = env->GetMethodID(stringClass, "<init>", "([BLjava/lang/String;)V");
    jstring charset = env->NewStringUTF("UTF-8");
    auto result = static_cast<jstring>(env->NewObject(stringClass, constructor, bytes, charset));
    env->DeleteLocalRef(charset);
    env->DeleteLocalRef(stringClass);
    env->DeleteLocalRef(bytes);
    return result;
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_zu_videoplayer_VideoPlayer_nGetAudioTracks(JNIEnv *env, jobject instance, jlong handle)
{
    const std::vector<AudioStreamInfo> streams = fromHandle(handle)->core.getAudioStreamsInfo();
    jclass trackClass = env->FindClass("com/zu/videoplayer/bean/AudioTrack");
    if (trackClass == nullptr) {
        return nullptr;
    }
    // 与Kotlin层AudioTrack的构造函数一致
    jmethodID constructor = env->GetMethodID(
            trackClass, "<init>", "(ILjava/lang/String;Ljava/lang/String;Ljava/lang/String;ILjava/lang/String;)V");
    if (constructor == nullptr) {
        return nullptr;
    }
    jobjectArray result = env->NewObjectArray(static_cast<jsize>(streams.size()), trackClass, nullptr);
    if (result == nullptr) {
        return nullptr;
    }
    for (size_t i = 0; i < streams.size(); i++) {
        const AudioStreamInfo &info = streams[i];
        jstring language = toJavaString(env, info.language);
        jstring title = toJavaString(env, info.title);
        jstring codecName = toJavaString(env, info.codecName);
        jstring channelLayout = toJavaString(env, info.channelLayout.description);
        jobject track = env->NewObject(trackClass, constructor, (jint) info.streamIndex, language, title, codecName,
                                       (jint) info.channelLayout.nbChannels, channelLayout);
        env->SetObjectArrayElement(result, static_cast<jsize>(i), track);
        for (jobject ref : {track, (jobject) language, (jobject) title, (jobject) codecName, (jobject) channelLayout}) {
            env->DeleteLocalRef(ref);
        }
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL
Java_com_zu_videoplayer_VideoPlayer_nGetCurrentAudioTrack(JNIEnv *env, jobject instance, jlong handle)
{
    return fromHandle(handle)->core.getCurrentAudioStreamIndex();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_zu_videoplayer_VideoPlayer_nSelectAudioTrack(JNIEnv *env, jobject instance, jlong handle, jint streamIndex)
{
    LOGD(TAG, "nSelectAudioTrack, player = %p, index = %d", fromHandle(handle), streamIndex);
    return fromHandle(handle)->core.selectAudioStream(streamIndex);
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_zu_videoplayer_VideoPlayer_nGetSubtitleTracks(JNIEnv *env, jobject instance, jlong handle)
{
    const std::vector<SubtitleStreamInfo> streams = fromHandle(handle)->core.getSubtitleStreamsInfo();
    jclass trackClass = env->FindClass("com/zu/videoplayer/bean/SubtitleTrack");
    if (trackClass == nullptr) {
        return nullptr;
    }
    // 与Kotlin层SubtitleTrack的构造函数一致
    jmethodID constructor = env->GetMethodID(
            trackClass, "<init>", "(ILjava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
    if (constructor == nullptr) {
        return nullptr;
    }
    jobjectArray result = env->NewObjectArray(static_cast<jsize>(streams.size()), trackClass, nullptr);
    if (result == nullptr) {
        return nullptr;
    }
    for (size_t i = 0; i < streams.size(); i++) {
        const SubtitleStreamInfo &info = streams[i];
        jstring language = toJavaString(env, info.language);
        jstring title = toJavaString(env, info.title);
        jstring codecName = toJavaString(env, info.codecName);
        jobject track = env->NewObject(trackClass, constructor, (jint) info.streamIndex, language, title, codecName);
        env->SetObjectArrayElement(result, static_cast<jsize>(i), track);
        for (jobject ref : {track, (jobject) language, (jobject) title, (jobject) codecName}) {
            env->DeleteLocalRef(ref);
        }
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL
Java_com_zu_videoplayer_VideoPlayer_nGetCurrentSubtitleTrack(JNIEnv *env, jobject instance, jlong handle)
{
    return fromHandle(handle)->core.getCurrentSubtitleStreamIndex();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_zu_videoplayer_VideoPlayer_nSelectSubtitleTrack(JNIEnv *env, jobject instance, jlong handle, jint streamIndex)
{
    LOGD(TAG, "nSelectSubtitleTrack, player = %p, index = %d", fromHandle(handle), streamIndex);
    return fromHandle(handle)->core.selectSubtitleStream(streamIndex);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_zu_videoplayer_MainActivity_stringFromJNI(
        JNIEnv *env,
        jobject /* this */) {
    std::string hello = "Hello from C++";
    return env->NewStringUTF(hello.c_str());
}
