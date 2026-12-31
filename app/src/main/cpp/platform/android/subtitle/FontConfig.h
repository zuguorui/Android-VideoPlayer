#pragma once

#include <string>

/**
 * 生成fontconfig的配置文件，让libass可以使用系统字体。
 * @param cacheDir 应用的缓存目录，字体的扫描结果也保存在这里
 * @return 配置文件的路径，失败时为空
 */
std::string prepareFontConfig(const std::string &cacheDir);
