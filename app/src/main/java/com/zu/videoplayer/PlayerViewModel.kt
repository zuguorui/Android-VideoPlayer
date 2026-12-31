package com.zu.videoplayer

import android.view.Surface
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.zu.videoplayer.bean.AudioTrack
import com.zu.videoplayer.bean.SubtitleTrack
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import timber.log.Timber

/** 播放页的状态。进度更新频繁，单独放在[PlayerViewModel.positionMs] */
data class PlayerUiState(
    val isPlaying: Boolean = false,
    val durationMs: Long = 0,
    val audioTracks: List<AudioTrack> = emptyList(),
    /** 当前音频轨道的[AudioTrack.streamIndex]，没有音频时为-1 */
    val currentAudioTrack: Int = -1,
    val subtitleTracks: List<SubtitleTrack> = emptyList(),
    /** 当前字幕轨道的[SubtitleTrack.streamIndex]，没有显示字幕时为-1 */
    val currentSubtitleTrack: Int = -1
)

/**
 * 持有播放器和播放状态，页面只负责观察和转发操作。
 *
 * 页面退到后台或者重建时播放器不受影响，只是暂时没有Surface。所有方法只能在主线程调用。
 */
class PlayerViewModel(savedStateHandle: SavedStateHandle) : ViewModel() {

    private val path: String? = savedStateHandle[KEY_URL]

    private val player = VideoPlayer()

    private var isOpened = false

    /** seek还没有完成，期间的进度是旧的，要忽略 */
    private var isSeeking = false

    private var surface: Surface? = null

    private val _state = MutableStateFlow(PlayerUiState())
    val state: StateFlow<PlayerUiState> = _state.asStateFlow()

    private val _positionMs = MutableStateFlow(0L)
    val positionMs: StateFlow<Long> = _positionMs.asStateFlow()

    /** 在Native的线程里回调，转到主线程处理 */
    private val playListener = object : PlayListener {
        override fun onProgressChanged(positionMS: Long) {
            viewModelScope.launch {
                if (!isSeeking) {
                    _positionMs.value = positionMS
                }
            }
        }

        override fun onPlayStateChanged(playState: Int) {
            viewModelScope.launch { handlePlayState(playState) }
        }
    }

    init {
        player.setListener(playListener)
    }

    private fun handlePlayState(playState: Int) {
        when (playState) {
            PLAY_STATE_START -> {
                Timber.d("PLAY_STATE_START")
                _state.update { it.copy(isPlaying = true) }
            }

            PLAY_STATE_PAUSE -> {
                Timber.d("PLAY_STATE_PAUSE")
                _state.update { it.copy(isPlaying = false) }
            }

            PLAY_STATE_COMPLETE -> {
                Timber.d("PLAY_STATE_COMPLETE")
                _state.update { it.copy(isPlaying = false) }
                player.seek(0)
            }

            PLAY_STATE_SEEK_START -> {
                Timber.d("PLAY_STATE_SEEK_START")
            }

            PLAY_STATE_SEEK_COMPLETE -> {
                Timber.d("PLAY_STATE_SEEK_COMPLETE")
                isSeeking = false
            }
        }
    }

    /** 开始在surface上显示。第一次调用时打开文件，之后只更换显示的位置 */
    fun attachSurface(surface: Surface) {
        this.surface = surface
        player.setSurface(surface)
        if (!isOpened) {
            open()
        }
    }

    /** 停止在surface上显示，播放不受影响。返回后不会再使用它 */
    fun detachSurface(surface: Surface) {
        // 可能已经换成了新页面的Surface
        if (this.surface === surface) {
            this.surface = null
            player.setSurface(null)
        }
    }

    fun setSurfaceSize(width: Int, height: Int) {
        player.setSize(width, height)
    }

    private fun open() {
        isOpened = path != null && player.open(path)
        if (!isOpened) {
            Timber.e("open failed")
            return
        }
        _state.update {
            it.copy(
                durationMs = player.getDuration(),
                audioTracks = player.getAudioTracks(),
                currentAudioTrack = player.getCurrentAudioTrack(),
                subtitleTracks = player.getSubtitleTracks(),
                currentSubtitleTrack = player.getCurrentSubtitleTrack()
            )
        }
    }

    fun togglePlay() {
        if (state.value.isPlaying) {
            player.pause()
        } else {
            player.start()
        }
    }

    fun pause() {
        player.pause()
    }

    fun seekTo(positionMs: Long) {
        if (!isOpened) {
            return
        }
        isSeeking = true
        _positionMs.value = positionMs
        player.seek(positionMs)
    }

    /** 返回false表示新的轨道无法播放，仍然使用原来的轨道 */
    fun selectAudioTrack(streamIndex: Int): Boolean {
        val success = player.selectAudioTrack(streamIndex)
        _state.update { it.copy(currentAudioTrack = player.getCurrentAudioTrack()) }
        return success
    }

    /** -1表示关闭字幕。返回false表示新的轨道无法打开，仍然使用原来的轨道 */
    fun selectSubtitleTrack(streamIndex: Int): Boolean {
        val success = player.selectSubtitleTrack(streamIndex)
        _state.update { it.copy(currentSubtitleTrack = player.getCurrentSubtitleTrack()) }
        return success
    }

    override fun onCleared() {
        Timber.d("onCleared")
        player.release()
    }

    companion object {
        /** 要播放的文件路径或地址，由启动页面的Intent传入 */
        const val KEY_URL = "url"
    }
}
