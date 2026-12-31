# 播放器Native部分overview

## 功能

基于FFmpeg实现播放、拉流、推流。具有一定的跨平台能力。

## 文件夹结构


| 文件夹                    | 作用                    |
|------------------------|-----------------------|
| FFmpeg、librtmp、openssl | 第三方库的头文件              |
| base                   | 基础模块，例如封装好的解码器        |
| defines                | 一些定义、枚举等              |
| h264_analyze           | 一些用于H264裸流分析的工具       |
| interface              | 接口定义                  |
| model                  | 数据类                   |
| platform               | 平台相关代码。平台差异都隔离在这个文件夹内 |
| util                   | 工具函数                  |
| ./                     | 最终功能实现大类，例如播放器、推流、拉流等 |


## 主要类和流程

```
PlayerCore ──┬─ FFmpegDecoder            读流、解码、帧队列，不含平台代码
             │    └─ FFmpegCodec         单个编解码器的封装
             ├─ SyncEngine               音画同步
             ├─ IAudioOutput → OboePlayer
             └─ IVideoOutput → OpenGLESPlayer2
                                 ├─ VsyncSource     进程内共用的vsync信号
                                 ├─ HWImageReader   接收MediaCodec输出的图像
                                 └─ GLESRender      管理EGLWindow和IRenderLogic
```

- PlayerCore: 播放统筹类，负责初始化解码、音视频输出、音视频同步等。控制接口线程安全，对外的回调都在TaskQueue里执行。
- FFmpegDecoder: 解码类，管理文件各轨道切换等。读流、音频解码、视频解码、seek各有一个线程。
- SyncEngine: 有音频时以音频为主时钟，没有音频时以视频为时钟。负责等待、丢帧，以及判断播放完成（两路都结束才算完成），见下面的“音画同步”。
- VideoPlayer（Kotlin）: 每个实例对应一个独立的PlayerCore，JNI（`platform/android/native-lib.cpp`）通过句柄区分，没有全局状态，所以多个页面可以同时存在。
- OutputFactory: 创建当前平台的音视频输出，上层只接触接口。

音视频都是**拉模式**：音频在oboe的数据回调里调用`requireAudio`，视频在每次vsync时调用`requireVideo`，由SyncEngine决定这一次给不给帧；真正输出后，再通过`updatePtsUS`更新时钟。

视频用vsync的时间选帧，而不是渲染线程醒来的时间；送出时再用`eglPresentationTimeANDROID`指定在之后第几个vsync显示，并留够绘制和系统合成的时间。这样绘制快慢不影响画面实际显示的时刻，每一帧停留的时间才是均匀的。

### 音画同步

音频回调的时间不均匀，直接用音频时钟选帧，画面会忽快忽慢。所以视频走自己的时钟，音频时钟只用来检查偏差。

起播和seek后：等音视频都解出第一帧 → 音频先输出 → 视频时钟从音频时钟的位置起步 → 第一帧到时间才显示。没有音频、音频开始得晚或者已经结束时，视频直接开始。

正常播放时，看视频时钟和音频时钟的平均偏差：

| 偏差 | 处理 |
|:--|:--|
| 100ms以内 | 不处理，视频严格按时间戳显示 |
| 100~500ms | 视频时钟调快或调慢5%，直到偏差接近0 |
| 超过500ms | 视频时钟直接对齐音频，例如音频断供或者时间戳跳变 |

音频的输出延迟在打开设备时确定（缓存时长加上固定的设备延迟），不实时查询，也不包含蓝牙设备的延迟。

### 打开

```
FFmpegDecoder.open
  → onPrepareHWDevice        创建视频输出，由它提供AVHWDeviceContext（返回空则软解）
  → avcodec_open2            硬解失败时自动退回软解
  → onFormatChanged          打开音频输出、视频输出
  → 渲染线程拿到第一帧        按帧的实际格式创建EGLWindow和RenderLogic
```

### 硬解零拷贝

```
MediaCodec → AImageReader的Surface → AImage → AHardwareBuffer → EGLImage → GL_TEXTURE_EXTERNAL_OES
```

- 解码得到的`AV_PIX_FMT_MEDIACODEC`帧里没有像素数据，只有输出buffer的引用。渲染时调用`av_mediacodec_release_buffer`，图像才会送到AImageReader。
- 不要调用`av_jni_set_java_vm`。没有调用时FFmpeg使用NDK方式的MediaCodec，`AVMediaCodecDeviceContext.native_window`才有效。
- 硬解帧占用解码器的输出buffer，所以硬解时帧队列只有3帧。
- 渲染端同时持有两张图像：正在显示的，和GPU可能还在读取的上一张。
- 解码器的buffer有对齐填充，采样时要按`AImage_getCropRect`裁剪，否则会有绿边。

软解支持YUV420P、YUVJ420P、NV12、NV21，通过PBO上传纹理，YUV转RGB的矩阵按帧的色彩空间和范围计算。

### 多声道

超过两个声道的音频，由`OboePlayer`通过`AudioConverter`（swresample）下混为立体声再输出。

不能按源的声道数打开音频流。AAudio只指定声道数时，多声道数据会被当作没有含义的编号声道，打开不会失败，但扬声器和耳机只播放前两个，而影片的人声主要在中置声道，结果就是只有背景音没有人声。指定声道含义的接口要Android 12L以上才有，也查不到当前设备真实的声道数，所以没有做多声道直出。

### 切换轨道

`PlayerCore::selectAudioStream`、`selectVideoStream`：

```
等待正在进行的seek → 记下当前位置 → 关闭旧的输出和解码器 → 打开新的 → 精确seek回到记下的位置
```

- 没有选中的轨道在解封装时就被跳过了，所以新轨道的数据必须seek回来重新读取。
- 普通seek从关键帧开始播放，用在这里画面会倒退。精确seek（`FFmpegDecoder::seek`的`accurate`）从关键帧开始解码，但丢弃目标位置之前的帧。
- 新的音轨解码器或音频输出打不开时，恢复原来的音轨。

### 关闭

顺序不能变：

```
停止读流和解码线程 → 关闭音频输出 → 关闭视频输出（停止渲染线程） → 释放SyncEngine手里的帧 → 关闭解码器
```

硬解帧释放时会访问解码器，所以必须在关闭解码器之前释放所有的帧。AImageReader由AVHWDeviceContext和视频输出共同持有，解码器关闭之后才会真正销毁。

### 其他注意点

- AChoreographer没有销毁接口，不能每个渲染线程各建一个，否则每次打开视频都会泄漏fd，所以由VsyncSource在一个常驻线程里统一创建。
- 画面更新很少时系统会降低vsync回调的频率，渲染线程超过20ms没有收到vsync会主动检查一次。
- 音频数据全部送出后，要等设备缓存里的声音放完才算播放完成。
- 解码器在运行中失效时，这一路按播放结束处理，另一路继续播放，seek后会重新尝试。

### 加锁约定

- `PlayerCore::controlLock`串行化所有控制操作。音频线程、渲染线程、seek线程都不能获取它，否则停止这些线程时会死锁。
- `onSeekStateChanged`在seek线程回调，里面不能调用PlayerCore的控制接口。

## 限制

- 只支持arm64-v8a，minSdk为26（`AImageReader_newWithUsage`的要求）。
- 软解不支持10bit。
- PQ、HLG视频在设备支持对应的EGL扩展时直接按HDR输出，没有做HDR转SDR的色调映射。
