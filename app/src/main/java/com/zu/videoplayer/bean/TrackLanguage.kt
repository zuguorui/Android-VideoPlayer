package com.zu.videoplayer.bean

import java.util.Locale

/** ISO 639-2里有20种语言存在两种代码，mkv常用的是书目代码，而Locale只认识另一种 */
private val BIBLIOGRAPHIC_CODES = mapOf(
    "alb" to "sq", "arm" to "hy", "baq" to "eu", "bur" to "my", "chi" to "zh",
    "cze" to "cs", "dut" to "nl", "fre" to "fr", "geo" to "ka", "ger" to "de",
    "gre" to "el", "ice" to "is", "mac" to "mk", "mao" to "mi", "may" to "ms",
    "per" to "fa", "rum" to "ro", "slo" to "sk", "tib" to "bo", "wel" to "cy"
)

/** 把文件里记录的语言代码转换成中文名称，没有或无法识别时返回null */
fun languageDisplayName(language: String): String? {
    val code = language.trim().lowercase(Locale.ROOT)
    if (code.isEmpty() || code == "und") {
        return null
    }
    val locale = Locale.forLanguageTag(BIBLIOGRAPHIC_CODES[code] ?: code)
    return locale.getDisplayLanguage(Locale.SIMPLIFIED_CHINESE).takeIf { it.isNotEmpty() }
}
