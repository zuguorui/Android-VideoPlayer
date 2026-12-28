//
// Created by 祖国瑞 on 2022/9/28.
//

#pragma once

#include "interface/IAudioOutput.h"
#include "interface/IVideoOutput.h"

/**
 * 创建当前平台的音视频输出。上层只依赖接口，不直接接触平台相关的类。
 */
IAudioOutput *createAudioOutput();

/// surface: 平台相关的显示目标，Android为ANativeWindow
IVideoOutput *createVideoOutput(void *surface);
