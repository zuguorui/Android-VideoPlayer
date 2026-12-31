package com.zu.videoplayer.bean

/**
 * 视频里的一条音频轨道。由native层创建，修改构造函数时要同步修改native-lib.cpp。
 *
 * [language]是文件里记录的语言代码，和[title]一样，没有时为空字符串。
 */
data class AudioTrack(
    val streamIndex: Int,
    val language: String,
    val title: String,
    val codecName: String,
    val channelCount: Int,
    val channelLayout: String
) {
    /** 语言的中文名称，没有或无法识别时返回null */
    val languageName: String?
        get() = languageDisplayName(language)
}
