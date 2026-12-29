package com.zu.videoplayer.bean

import java.util.Locale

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
        get() {
            val code = language.trim().lowercase(Locale.ROOT)
            if (code.isEmpty() || code == "und") {
                return null
            }
            val locale = Locale.forLanguageTag(BIBLIOGRAPHIC_CODES[code] ?: code)
            return locale.getDisplayLanguage(Locale.SIMPLIFIED_CHINESE).takeIf { it.isNotEmpty() }
        }

    companion object {
        /** ISO 639-2里有20种语言存在两种代码，mkv常用的是书目代码，而Locale只认识另一种 */
        private val BIBLIOGRAPHIC_CODES = mapOf(
            "alb" to "sq", "arm" to "hy", "baq" to "eu", "bur" to "my", "chi" to "zh",
            "cze" to "cs", "dut" to "nl", "fre" to "fr", "geo" to "ka", "ger" to "de",
            "gre" to "el", "ice" to "is", "mac" to "mk", "mao" to "mi", "may" to "ms",
            "per" to "fa", "rum" to "ro", "slo" to "sk", "tib" to "bo", "wel" to "cy"
        )
    }
}
