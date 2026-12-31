package com.zu.videoplayer

import android.content.Intent
import androidx.appcompat.app.AppCompatActivity
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.*
import android.widget.SeekBar
import android.widget.Toast
import android.window.OnBackInvokedCallback
import android.window.OnBackInvokedDispatcher
import androidx.activity.OnBackPressedDispatcher
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import androidx.appcompat.app.AlertDialog
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.core.view.isVisible
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import com.zu.videoplayer.bean.AudioTrack
import com.zu.videoplayer.bean.SubtitleTrack
import com.zu.videoplayer.databinding.ActivityPlayBinding
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch
import timber.log.Timber
import java.util.Locale
import kotlin.math.round

fun formatDuration(duration: Long): String {
    val totalSeconds: Int = round(duration.toFloat() / 1000).toInt()
    val totalMinutes = totalSeconds / 60
    val seconds: Int = totalSeconds % 60
    val minutes: Int = totalMinutes % 60
    val hours: Int = totalMinutes / 60

    var result = "${if (hours == 0) "" else String.format("%02d:", hours)}${
        String.format(
            "%02d",
            minutes
        )
    }:${String.format("%02d", seconds)}"

    return result
}

class PlayActivity : AppCompatActivity() {

    private lateinit var surfaceView: SurfaceView

    private lateinit var binding: ActivityPlayBinding

    private val viewModel: PlayerViewModel by viewModels()

    private val surfaceViewCallback: SurfaceHolder.Callback = object : SurfaceHolder.Callback {
        override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
            viewModel.setSurfaceSize(width, height)
        }

        override fun surfaceDestroyed(holder: SurfaceHolder) {
            viewModel.detachSurface(holder.surface)
        }

        override fun surfaceCreated(holder: SurfaceHolder) {
            viewModel.attachSurface(holder.surface)
        }
    }

    private val handler = Handler(Looper.getMainLooper())

    private var trackDialog: AlertDialog? = null

    /** 手指正在拖动进度条，此时滑块不跟随播放进度 */
    private var isTracking = false

    /** 控制栏的目标状态。淡出过程中控制栏仍是visible，不能用isVisible判断 */
    private var controlsVisible = true

    private val hideControlsRunnable = Runnable { hideControls() }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        binding = ActivityPlayBinding.inflate(layoutInflater)

        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        setContentView(binding.root)

        window.navigationBarColor = 0x60000000.toInt()
        window.statusBarColor = 0x60000000.toInt()


        hideSystemBars(window)



        addSurfaceView()

        initViews()

        observeViewModel()
    }

    /** 控制system bars隐藏及外观 */
    private fun hideSystemBars(window: Window) {
        WindowCompat.getInsetsController(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.navigationBars())
            hide(WindowInsetsCompat.Type.statusBars())
            // 控制状态栏色彩。light代表适配浅色界面，那么状态栏文本就是深色的
            // isAppearanceLightStatusBars = false
            // 控制system bars的行为。什么时候隐藏的bars会出现。这里是如果在bar区域滑动，则短暂出现，然后消失。
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    private fun observeViewModel() {
        lifecycleScope.launch {
            repeatOnLifecycle(Lifecycle.State.STARTED) {
                launch { viewModel.state.collect { render(it) } }
                launch {
                    viewModel.positionMs.collect {
                        if (!isTracking) {
                            binding.seekPos.progress = round(it.toFloat() / 1000).toInt()
                            binding.tvPos.text = formatDuration(it)
                        }
                    }
                }
                launch {
                    viewModel.state.map { it.isPlaying }.distinctUntilChanged().collect { isPlaying ->
                        // 暂停和播放完成时把控制栏显示出来
                        if (isPlaying) scheduleHideControls() else showControls()
                    }
                }
            }
        }
    }

    private fun render(state: PlayerUiState) {
        binding.btnPlay.text = if (state.isPlaying) "暂停" else "播放"
        binding.seekPos.max = (state.durationMs / 1000).toInt()
        binding.tvDuration.text = formatDuration(state.durationMs)
        binding.btnAudioTrack.isVisible = state.audioTracks.size > 1
        binding.btnSubtitleTrack.isVisible = state.subtitleTracks.isNotEmpty()
    }

    private fun initViews() {
        initControlsToggle()

        binding.btnAudioTrack.setOnClickListener { showAudioTrackDialog() }
        binding.btnSubtitleTrack.setOnClickListener { showSubtitleTrackDialog() }

        binding.btnPlay.setOnClickListener { viewModel.togglePlay() }

        binding.seekPos.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(seekBar: SeekBar?, progress: Int, fromUser: Boolean) {

            }

            override fun onStartTrackingTouch(seekBar: SeekBar?) {
                isTracking = true
                cancelHideControls()
            }

            override fun onStopTrackingTouch(seekBar: SeekBar?) {
                //seekBar max is second, need translate to ms.
                val progress = seekBar!!.progress
                isTracking = false
                viewModel.seekTo(progress * 1000L)
                scheduleHideControls()
            }
        })
    }

    /** 点击画面时切换控制栏 */
    private fun initControlsToggle() {
        // 只用OnClickListener的话，从屏幕边缘滑出system bars也会被当成点击，所以由GestureDetector识别单击
        val gestureDetector = GestureDetector(this, object : GestureDetector.SimpleOnGestureListener() {
            override fun onDown(e: MotionEvent): Boolean = true

            override fun onSingleTapUp(e: MotionEvent): Boolean = binding.rootLayout.performClick()
        })
        binding.rootLayout.setOnTouchListener { _, event ->
            gestureDetector.onTouchEvent(event)
            true
        }
        binding.rootLayout.setOnClickListener {
            if (controlsVisible) hideControls() else showControls()
        }
    }

    private fun showControls() {
        controlsVisible = true
        binding.controlBar.animate().cancel()
        binding.controlBar.isVisible = true
        binding.controlBar.animate().alpha(1f).setDuration(CONTROLS_FADE_MS)
        scheduleHideControls()
    }

    private fun hideControls() {
        cancelHideControls()
        controlsVisible = false
        binding.controlBar.animate().cancel()
        binding.controlBar.animate().alpha(0f).setDuration(CONTROLS_FADE_MS)
            // 只有透明度为0的话，按钮还能点到
            .withEndAction { binding.controlBar.isVisible = false }
    }

    /** 重新开始计时。没在播放、正在拖动进度条或者打开了对话框时不自动隐藏 */
    private fun scheduleHideControls() {
        cancelHideControls()
        if (controlsVisible && viewModel.state.value.isPlaying && !isTracking && trackDialog?.isShowing != true) {
            handler.postDelayed(hideControlsRunnable, CONTROLS_HIDE_DELAY_MS)
        }
    }

    private fun cancelHideControls() {
        handler.removeCallbacks(hideControlsRunnable)
    }

    /** 每次按下都会调用，包括控制栏里的按钮 */
    override fun onUserInteraction() {
        super.onUserInteraction()
        scheduleHideControls()
    }

    override fun onResume() {
        super.onResume()
        showControls()
    }

    override fun onPause() {
        super.onPause()
        cancelHideControls()
        if (isFinishing) {
            // onDestroy可能要过一会才执行，先停下来，避免和新打开的页面同时出声
            viewModel.pause()
        }
    }

    override fun onDestroy() {
        Timber.d("onDestroy")
        trackDialog?.apply {
            setOnDismissListener(null)
            dismiss()
        }
        cancelHideControls()
        super.onDestroy()
    }

    override fun onBackPressed() {
        if (App.task == Task.PLAY_STREAM) {
            val intent = Intent(this, MainActivity::class.java)
            intent.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP)
            startActivity(intent)
        } else {
            super.onBackPressed()
        }
    }


    private fun showAudioTrackDialog() {
        val state = viewModel.state.value
        val tracks = state.audioTracks
        val labels = tracks.mapIndexed { i, track -> audioTrackLabel(i, track) }
        val current = tracks.indexOfFirst { it.streamIndex == state.currentAudioTrack }
        showTrackDialog(R.string.audio_track, labels, current) { which ->
            if (!viewModel.selectAudioTrack(tracks[which].streamIndex)) {
                Toast.makeText(this, R.string.audio_track_not_supported, Toast.LENGTH_SHORT).show()
            }
        }
    }

    private fun showSubtitleTrackDialog() {
        val state = viewModel.state.value
        val tracks = state.subtitleTracks
        // 第一项是关闭
        val labels = listOf(getString(R.string.subtitle_off)) + tracks.mapIndexed { i, track -> subtitleTrackLabel(i, track) }
        val current = tracks.indexOfFirst { it.streamIndex == state.currentSubtitleTrack } + 1
        showTrackDialog(R.string.subtitle_track, labels, current) { which ->
            if (!viewModel.selectSubtitleTrack(if (which == 0) -1 else tracks[which - 1].streamIndex)) {
                Toast.makeText(this, R.string.subtitle_track_not_supported, Toast.LENGTH_SHORT).show()
            }
        }
    }

    private fun showTrackDialog(title: Int, labels: List<String>, current: Int, onSelected: (Int) -> Unit) {
        if (trackDialog?.isShowing == true) {
            return
        }
        // 使用控制栏的主题，保持深色
        val dialog = MaterialAlertDialogBuilder(binding.btnPlay.context, R.style.ThemeOverlay_App_PlayerDialog)
            .setTitle(title)
            .setSingleChoiceItems(labels.toTypedArray(), current) { dialog, which ->
                dialog.dismiss()
                onSelected(which)
            }
            .create()
        // 对话框是单独的窗口，不隐藏的话弹出时system bars会跟着出现
        dialog.window?.let { hideSystemBars(it) }
        dialog.setOnDismissListener { scheduleHideControls() }
        dialog.show()
        trackDialog = dialog
        cancelHideControls()
    }

    private fun subtitleTrackLabel(index: Int, track: SubtitleTrack): String {
        val names = listOfNotNull(track.languageName, track.title.trim().ifEmpty { null })
            .ifEmpty { listOf(getString(R.string.subtitle_track_number, index + 1)) }
        return (names + track.formatName).joinToString(" · ")
    }

    private fun audioTrackLabel(index: Int, track: AudioTrack): String {
        val names = listOfNotNull(track.languageName, track.title.trim().ifEmpty { null })
            .ifEmpty { listOf(getString(R.string.audio_track_number, index + 1)) }
        val channels = when (track.channelCount) {
            1 -> getString(R.string.audio_channel_mono)
            2 -> getString(R.string.audio_channel_stereo)
            // FFmpeg的布局名称可能带有后缀，例如"5.1(side)"，只显示前面的数字
            else -> CHANNEL_LAYOUT_NUMBER.find(track.channelLayout)?.value
                ?: getString(R.string.audio_channel_count, track.channelCount)
        }
        return (names + track.codecName.uppercase(Locale.ROOT) + channels)
            .filter { it.isNotEmpty() }
            .joinToString(" · ")
    }

    private fun addSurfaceView() {
        surfaceView = SurfaceView(this)
        var holder = surfaceView.holder
        holder.addCallback(surfaceViewCallback)
        holder.setType(SurfaceHolder.SURFACE_TYPE_PUSH_BUFFERS)
        var layoutParams = ViewGroup.LayoutParams(1920, 1080)
        layoutParams.width = ViewGroup.LayoutParams.MATCH_PARENT
        layoutParams.height = ViewGroup.LayoutParams.MATCH_PARENT
        surfaceView.layoutParams = layoutParams
        binding.rootLayout.addView(surfaceView, 0)
    }

    companion object {
        private val TAG = "PlayActivity"
        private val CHANNEL_LAYOUT_NUMBER = Regex("""^\d+(\.\d+)+""")
        private const val CONTROLS_HIDE_DELAY_MS = 3000L
        private const val CONTROLS_FADE_MS = 200L
    }
}
