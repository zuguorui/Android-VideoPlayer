package com.zu.videoplayer

import android.view.Surface

/**
 * Native播放器的封装。每个实例对应一个独立的native播放器，互不影响。
 *
 * 只能在主线程调用。用完必须调用[release]，之后的所有调用都会被忽略。
 */
class VideoPlayer {

    /** native播放器的句柄，0表示已经释放 */
    private var handle: Long = nCreate()

    /** 下一次[open]时生效 */
    fun setSurface(surface: Surface) {
        if (handle != 0L) nSetSurface(handle, surface)
    }

    fun setSize(width: Int, height: Int) {
        if (handle != 0L) nSetSize(handle, width, height)
    }

    fun setListener(listener: PlayListener?) {
        if (handle != 0L) nSetListener(handle, listener)
    }

    fun open(path: String): Boolean {
        return handle != 0L && nOpen(handle, path)
    }

    fun start() {
        if (handle != 0L) nStart(handle)
    }

    fun pause() {
        if (handle != 0L) nPause(handle)
    }

    fun seek(positionMS: Long) {
        if (handle != 0L) nSeek(handle, positionMS)
    }

    /** 时长，单位毫秒 */
    fun getDuration(): Long {
        return if (handle != 0L) nGetDuration(handle) else 0
    }

    fun isPlaying(): Boolean {
        return handle != 0L && nIsPlaying(handle)
    }

    fun release() {
        if (handle != 0L) {
            nDestroy(handle)
            handle = 0
        }
    }

    private external fun nCreate(): Long
    private external fun nDestroy(handle: Long)
    private external fun nSetSurface(handle: Long, surface: Surface)
    private external fun nSetSize(handle: Long, width: Int, height: Int)
    private external fun nSetListener(handle: Long, listener: PlayListener?)
    private external fun nOpen(handle: Long, path: String): Boolean
    private external fun nStart(handle: Long)
    private external fun nPause(handle: Long)
    private external fun nSeek(handle: Long, positionMS: Long)
    private external fun nGetDuration(handle: Long): Long
    private external fun nIsPlaying(handle: Long): Boolean

    companion object {
        init {
            System.loadLibrary("native-lib")
        }
    }
}
