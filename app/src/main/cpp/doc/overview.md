# 工程overview

基于FFmpeg的Android视频播放器，支持播放（本地文件、拉流）、录制和推流。播放部分的核心在Native层，具有一定的跨平台能力。

这份文档只讲工程结构和文档导览。每个文件做什么，见[代码地图](代码地图.md)。

## 文档导览

| 要做的事 | 先看 |
|:--|:--|
| 找某个功能在哪个文件 | [代码地图](代码地图.md) |
| 画面不均匀、丢帧、音画不同步、起播或seek后跳变、播放完成的判断 | [音画同步](音画同步.md) |
| 硬解、软解上传、HDR、EGL窗口、vsync信号 | [视频渲染](视频渲染.md) |
| 字幕不显示、位置或颜色不对、字体、编译libass | [字幕渲染](字幕渲染.md) |
| 声音不对、输出延迟、多声道 | [音频输出](音频输出.md) |
| 打开、关闭、切换轨道、解码器失效、线程和加锁 | [播放流程](播放流程.md) |

## 目录结构

| 目录 | 作用 |
|:--|:--|
| `app/src/main/cpp` | Native代码 |
| `app/src/main/java/com/zu/videoplayer` | Kotlin代码：界面、相机、编码，以及Native的封装 |
| `app/src/main/res` | 布局和主题 |
| `app/jniLibs` | 预编译的FFmpeg、openssl和libass |
| `tools` | 编译第三方库的脚本 |

Native代码（`app/src/main/cpp`）：

| 文件夹                    | 作用                    |
|------------------------|-----------------------|
| FFmpeg、librtmp、openssl、ass | 第三方库。FFmpeg、openssl和ass（libass）只有头文件，librtmp是源码 |
| base                   | 基础模块，例如封装好的解码器        |
| defines                | 一些定义、枚举等              |
| doc                    | 文档                    |
| h264_analyze           | 一些用于H264裸流分析的工具       |
| interface              | 接口定义                  |
| model                  | 数据类                   |
| platform               | 平台相关代码。平台差异都隔离在这个文件夹内 |
| subtitle               | 字幕渲染，不含平台代码           |
| util                   | 工具函数                  |
| ./                     | 最终功能实现大类，例如播放器、推流、拉流等 |

## 播放

```
PlayActivity → PlayerViewModel → VideoPlayer（Kotlin）→ native-lib.cpp（JNI）→ PlayerCore

PlayerCore ──┬─ FFmpegDecoder            读流、解码、帧队列，不含平台代码
             │    └─ FFmpegCodec         单个编解码器的封装
             ├─ SyncEngine               音画同步
             ├─ SubtitleRenderer         字幕排版，由libass完成
             ├─ IAudioOutput → OboePlayer
             └─ IVideoOutput → OpenGLESPlayer2
                                 ├─ VsyncSource     进程内共用的vsync信号
                                 ├─ HWImageReader   接收MediaCodec输出的图像
                                 └─ GLESRender      管理EGLWindow、IRenderLogic和SubtitleLayer
```

- PlayerCore: 播放统筹类，负责初始化解码、音视频输出、音视频同步等。控制接口线程安全，对外的回调都在TaskQueue里执行。
- FFmpegDecoder: 解码类，管理文件各轨道切换等。读流、音频解码、视频解码、seek各有一个线程。
- SyncEngine: 有音频时以音频为主时钟，没有音频时以视频为时钟。负责等待、丢帧，以及判断播放完成（两路都结束才算完成）。
- SubtitleRenderer: 在单独的线程里生成字幕画面，由视频输出叠加。
- PlayerViewModel: 持有VideoPlayer和播放状态，生命周期比页面长。PlayActivity只观察状态、转发操作、提供Surface。
- VideoPlayer（Kotlin）: 每个实例对应一个独立的PlayerCore，JNI（`platform/android/native-lib.cpp`）通过句柄区分，没有全局状态，所以多个页面可以同时存在。
- OutputFactory: 创建当前平台的音视频输出，上层只接触接口。

## 录制和推流

```
相机（BaseCameraLogic）→ VideoEncoder ─┐
麦克风（AudioInput）   → AudioEncoder ─┴→ FFmpegUrlMuxer / RtmpPusher（Kotlin → JNI → C++）→ FFmpegMuxer
```

- 编码用Android的MediaCodec，封装用FFmpeg。
- FFmpegUrlMuxer: 由FFmpeg输出，可以保存成文件，也可以推流。对应页面FFmpegMuxActivity。
- RtmpPusher: 自定义AVIOContext，把封装好的数据手动交给librtmp推流。对应页面RtmpPushActivity。

## 限制

- 只支持arm64-v8a，minSdk为26（`AImageReader_newWithUsage`的要求）。
- 软解不支持10bit。
- 只支持内嵌字幕，不支持外挂字幕文件。
- PQ、HLG视频在设备支持对应的EGL扩展时直接按HDR输出，没有做HDR转SDR的色调映射。
- `libavcodec.so`是FFmpeg 9.1加上游补丁288839e860c7（把容器里的色彩信息传给MediaCodec），重新编译或升级时不能丢，否则VP9 HDR视频会按SDR显示。
