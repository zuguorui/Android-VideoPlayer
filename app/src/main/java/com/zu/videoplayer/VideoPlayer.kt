package com.zu.videoplayer

import android.view.Surface
import com.zu.videoplayer.bean.AudioTrack
import com.zu.videoplayer.bean.SubtitleTrack

/**
 * Native播放器的封装。每个实例对应一个独立的native播放器，互不影响。
 *
 * 只能在主线程调用。用完必须调用[release]，之后的所有调用都会被忽略。
 */
class VideoPlayer {

    /** native播放器的句柄，0表示已经释放 */
    private var handle: Long = nCreate(App.context.cacheDir.path)

    /**
     * 可以在播放中更换。为null时继续播放，但不显示画面。返回后不会再使用旧的Surface。
     *
     * 第一次要在[open]之前设置，否则不会播放视频轨道。
     */
    fun setSurface(surface: Surface?) {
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

    /** 所有音频轨道，[open]成功后有效 */
    fun getAudioTracks(): List<AudioTrack> {
        return if (handle != 0L) nGetAudioTracks(handle)?.toList().orEmpty() else emptyList()
    }

    /** 当前音频轨道的[AudioTrack.streamIndex]，没有音频时为-1 */
    fun getCurrentAudioTrack(): Int {
        return if (handle != 0L) nGetCurrentAudioTrack(handle) else -1
    }

    /** 切换音频轨道，从当前位置继续播放。返回false表示新的轨道无法播放，仍然使用原来的轨道 */
    fun selectAudioTrack(streamIndex: Int): Boolean {
        return handle != 0L && nSelectAudioTrack(handle, streamIndex)
    }

    /** 所有字幕轨道，[open]成功后有效 */
    fun getSubtitleTracks(): List<SubtitleTrack> {
        return if (handle != 0L) nGetSubtitleTracks(handle)?.toList().orEmpty() else emptyList()
    }

    /** 当前字幕轨道的[SubtitleTrack.streamIndex]，没有显示字幕时为-1 */
    fun getCurrentSubtitleTrack(): Int {
        return if (handle != 0L) nGetCurrentSubtitleTrack(handle) else -1
    }

    /** 切换字幕轨道，-1表示关闭。返回false表示新的轨道无法打开，仍然使用原来的轨道 */
    fun selectSubtitleTrack(streamIndex: Int): Boolean {
        return handle != 0L && nSelectSubtitleTrack(handle, streamIndex)
    }

    fun release() {
        if (handle != 0L) {
            nDestroy(handle)
            handle = 0
        }
    }

    private external fun nCreate(cacheDir: String): Long
    private external fun nDestroy(handle: Long)
    private external fun nSetSurface(handle: Long, surface: Surface?)
    private external fun nSetSize(handle: Long, width: Int, height: Int)
    private external fun nSetListener(handle: Long, listener: PlayListener?)
    private external fun nOpen(handle: Long, path: String): Boolean
    private external fun nStart(handle: Long)
    private external fun nPause(handle: Long)
    private external fun nSeek(handle: Long, positionMS: Long)
    private external fun nGetDuration(handle: Long): Long
    private external fun nIsPlaying(handle: Long): Boolean
    private external fun nGetAudioTracks(handle: Long): Array<AudioTrack>?
    private external fun nGetCurrentAudioTrack(handle: Long): Int
    private external fun nSelectAudioTrack(handle: Long, streamIndex: Int): Boolean
    private external fun nGetSubtitleTracks(handle: Long): Array<SubtitleTrack>?
    private external fun nGetCurrentSubtitleTrack(handle: Long): Int
    private external fun nSelectSubtitleTrack(handle: Long, streamIndex: Int): Boolean

    companion object {
        init {
            System.loadLibrary("native-lib")
        }
    }
}
