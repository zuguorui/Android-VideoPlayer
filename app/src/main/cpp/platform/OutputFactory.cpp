//
// Created by 祖国瑞 on 2022/9/28.
//

#include "OutputFactory.h"

#if defined(OS_ANDROID)
#include "platform/android/audio_output/OboePlayer.h"
#include "platform/android/video_output/OpenGLESPlayer2.h"
#endif

IAudioOutput *createAudioOutput() {
#if defined(OS_ANDROID)
    return new OboePlayer();
#else
    // TODO: other platforms
    return nullptr;
#endif
}

IVideoOutput *createVideoOutput(void *surface) {
#if defined(OS_ANDROID)
    return surface ? new OpenGLESPlayer2((ANativeWindow *) surface) : nullptr;
#else
    // TODO: other platforms
    return nullptr;
#endif
}
