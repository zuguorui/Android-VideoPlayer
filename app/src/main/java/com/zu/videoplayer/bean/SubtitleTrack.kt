package com.zu.videoplayer.bean

import java.util.Locale

/**
 * 视频里的一条字幕轨道。由native层创建，修改构造函数时要同步修改native-lib.cpp。
 *
 * [language]是文件里记录的语言代码，和[title]一样，没有时为空字符串。
 */
data class SubtitleTrack(
    val streamIndex: Int,
    val language: String,
    val title: String,
    val codecName: String
) {
    /** 语言的中文名称，没有或无法识别时返回null */
    val languageName: String?
        get() = languageDisplayName(language)

    /** 格式的常用名称，FFmpeg的名称不直观 */
    val formatName: String
        get() = when (codecName) {
            "subrip" -> "SRT"
            "hdmv_pgs_subtitle" -> "PGS"
            "dvd_subtitle" -> "DVD"
            "dvb_subtitle" -> "DVB"
            "mov_text" -> "TX3G"
            else -> codecName.uppercase(Locale.ROOT)
        }
}
