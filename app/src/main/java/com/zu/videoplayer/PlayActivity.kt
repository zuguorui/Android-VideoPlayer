package com.zu.videoplayer

import android.content.Intent
import androidx.appcompat.app.AppCompatActivity
import android.os.Bundle
import android.os.Handler
import android.os.Message
import android.view.*
import android.widget.SeekBar
import android.widget.Toast
import android.window.OnBackInvokedCallback
import android.window.OnBackInvokedDispatcher
import androidx.activity.OnBackPressedDispatcher
import androidx.activity.enableEdgeToEdge
import androidx.appcompat.app.AlertDialog
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.core.view.isVisible
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import com.zu.videoplayer.bean.AudioTrack
import com.zu.videoplayer.bean.SubtitleTrack
import com.zu.videoplayer.databinding.ActivityPlayBinding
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

    private lateinit var player: VideoPlayer

    private var surfaceViewCallback: SurfaceHolder.Callback = object : SurfaceHolder.Callback {
        override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
            player.setSize(width, height)
        }

        override fun surfaceDestroyed(holder: SurfaceHolder) {
        }

        override fun surfaceCreated(holder: SurfaceHolder) {
            player.setSurface(holder.surface)
            player.open(filePath!!)
            runOnUiThread {
                var duration = player.getDuration()
                binding.seekPos.max = (duration / 1000).toInt()
                binding.tvDuration.text = formatDuration(duration)
                binding.btnAudioTrack.isVisible = player.getAudioTracks().size > 1
                binding.btnSubtitleTrack.isVisible = player.getSubtitleTracks().isNotEmpty()
            }
        }
    }

    private var handler: Handler = Handler {
        when (it.what) {
            PROGRESS_UPDATE -> {
                if (isSeeking) {
                    return@Handler true
                }
                val ms: Long = it.obj as Long
                val s: Int = round(ms.toFloat() / 1000).toInt()
                binding.seekPos.progress = s
                binding.tvPos.text = formatDuration(ms)
            }

            PLAY_STATE_UPDATE -> {
                when (it.arg1) {
                    PLAY_STATE_START -> {
                        Timber.d("PLAY_STATE_START")
                        binding.btnPlay.text = "暂停"
                        isPlaying = true
                    }

                    PLAY_STATE_PAUSE -> {
                        Timber.d("PLAY_STATE_PAUSE")
                        binding.btnPlay.text = "播放"
                        isPlaying = false
                    }

                    PLAY_STATE_COMPLETE -> {
                        Timber.d("PLAY_STATE_COMPLETE")
                        binding.btnPlay.text = "播放"
                        isPlaying = false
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

        }
        return@Handler true
    }

    private val playListener = object : PlayListener {
        override fun onProgressChanged(positionMS: Long) {
            handler.sendMessage(Message().apply {
                what = PROGRESS_UPDATE
                obj = positionMS
            })
        }

        override fun onPlayStateChanged(playState: Int) {
            handler.sendMessage(Message().apply {
                what = PLAY_STATE_UPDATE
                arg1 = playState
            })
        }
    }


    private var filePath: String? = null

    private var isPlaying = false

    private var isSeeking = false

    private var trackDialog: AlertDialog? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        binding = ActivityPlayBinding.inflate(layoutInflater)

        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        setContentView(binding.root)

        window.navigationBarColor = 0x60000000.toInt()
        window.statusBarColor = 0x60000000.toInt()


        hideSystemBars(window)



        filePath = intent.getStringExtra("url")

        player = VideoPlayer()
        binding.btnPlay.text = "播放"
        addSurfaceView()

        initViews()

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

    private fun initViews() {
        binding.btnAudioTrack.setOnClickListener { showAudioTrackDialog() }
        binding.btnSubtitleTrack.setOnClickListener { showSubtitleTrackDialog() }

        binding.btnPlay.setOnClickListener {
            if (isPlaying) {
                player.pause()
            } else {
                player.start()
            }
        }

        binding.seekPos.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(seekBar: SeekBar?, progress: Int, fromUser: Boolean) {

            }

            override fun onStartTrackingTouch(seekBar: SeekBar?) {
                isSeeking = true
            }

            override fun onStopTrackingTouch(seekBar: SeekBar?) {
                //seekBar max is second, need translate to ms.
                var progress = seekBar!!.progress
                player.seek((progress * 1000).toLong())
            }
        })
    }

    override fun onResume() {
        super.onResume()
        player.setListener(playListener)
    }

    override fun onPause() {
        super.onPause()
        player.setListener(null)
        if (isFinishing) {
            // onDestroy可能要过一会才执行，先停下来，避免和新打开的页面同时出声
            player.pause()
        }
    }

    override fun onDestroy() {
        Timber.d("onDestroy")
        trackDialog?.dismiss()
        player.release()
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
        val tracks = player.getAudioTracks()
        val labels = tracks.mapIndexed { i, track -> audioTrackLabel(i, track) }
        val current = tracks.indexOfFirst { it.streamIndex == player.getCurrentAudioTrack() }
        showTrackDialog(R.string.audio_track, labels, current) { which ->
            if (!player.selectAudioTrack(tracks[which].streamIndex)) {
                Toast.makeText(this, R.string.audio_track_not_supported, Toast.LENGTH_SHORT).show()
            }
        }
    }

    private fun showSubtitleTrackDialog() {
        val tracks = player.getSubtitleTracks()
        // 第一项是关闭
        val labels = listOf(getString(R.string.subtitle_off)) + tracks.mapIndexed { i, track -> subtitleTrackLabel(i, track) }
        val current = tracks.indexOfFirst { it.streamIndex == player.getCurrentSubtitleTrack() } + 1
        showTrackDialog(R.string.subtitle_track, labels, current) { which ->
            if (!player.selectSubtitleTrack(if (which == 0) -1 else tracks[which - 1].streamIndex)) {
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
        dialog.show()
        trackDialog = dialog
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
        const val PROGRESS_UPDATE: Int = 1
        const val PLAY_STATE_UPDATE: Int = 2
    }
}
