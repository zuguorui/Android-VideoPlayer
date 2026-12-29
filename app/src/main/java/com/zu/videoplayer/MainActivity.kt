package com.zu.videoplayer

import android.Manifest
import android.app.ActivityManager.AppTask
import android.content.Intent
import android.content.pm.PackageManager
import androidx.activity.enableEdgeToEdge
import androidx.appcompat.app.AppCompatActivity
import android.os.Build
import android.os.Bundle
import android.util.Log
import androidx.core.app.ActivityCompat
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.recyclerview.widget.RecyclerView
import com.permissionx.guolindev.PermissionX
import com.zu.videoplayer.adapter.VideoFileAdapter
import com.zu.videoplayer.bean.VideoBean
import com.zu.videoplayer.databinding.ActivityMainBinding
import com.zu.videoplayer.util.loadVideoFiles
import io.reactivex.Observable
import io.reactivex.android.schedulers.AndroidSchedulers
import io.reactivex.schedulers.Schedulers
import timber.log.Timber

class MainActivity : AppCompatActivity() {

    companion object{
        private val TAG = "MainActivity"
    }


    private lateinit var binding: ActivityMainBinding

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        binding = ActivityMainBinding.inflate(layoutInflater)
        setContentView(binding.root)
        binding.toolbar.applyWindowInsetsPadding(bottom = false)
        binding.content.applyWindowInsetsPadding()

//        PermissionX.init(this)
//            .permissions(
//                Manifest.permission.WRITE_EXTERNAL_STORAGE,
//                Manifest.permission.READ_EXTERNAL_STORAGE,
//                Manifest.permission.INTERNET)
//            .request(null)

        checkPermission()

        initViews()

        Timber.d("onCreate")
    }

    override fun onStart() {
        super.onStart()
        Timber.d("onStart")
    }

    override fun onResume() {
        super.onResume()
        Timber.d("onResume")
    }

    override fun onPause() {
        super.onPause()
        Timber.d("onPause")
    }

    override fun onStop() {
        super.onStop()
        Timber.d("onStop")
    }

    override fun onDestroy() {
        super.onDestroy()
        Timber.d("onDestroy")
    }

    private fun initViews() {
        binding.btnPlayLocal.setOnClickListener {
            App.task = Task.PLAY_LOCAL_FILE
            val intent = Intent(this, FileListActivity::class.java)
            startActivity(intent)
        }

        binding.btnPlayStream.setOnClickListener {
            App.task = Task.PLAY_STREAM
            val intent = Intent(this, SettingActivity::class.java)
            intent.putExtra(SettingActivity.KEY_SETTING_FLAGS, SettingActivity.SETTING_FLAG_SET_PULL_STREAM_URL)
            startActivity(intent)
        }

        binding.btnFfmpegMux.setOnClickListener {
            App.task = Task.NATIVE_ENCODE_FFMPEG_MUX
            val intent = Intent(this, FFmpegMuxActivity::class.java)
            startActivity(intent)
        }

        binding.btnRtmpLivePush.setOnClickListener {
            App.task = Task.RTMP_LIVE_PUSH
            val intent = Intent(this, RtmpPushActivity::class.java)
            startActivity(intent)
        }

    }

    fun listPermissions(): ArrayList<String>
    {
        var result = ArrayList<String>()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            // Android 13 起旧的存储权限失效，读视频需要单独的媒体权限
            result.add(Manifest.permission.READ_MEDIA_VIDEO)
        } else {
            result.add(Manifest.permission.READ_EXTERNAL_STORAGE)
            result.add(Manifest.permission.WRITE_EXTERNAL_STORAGE)
        }
        result.add(Manifest.permission.INTERNET)
        result.add(Manifest.permission.CAMERA)
        result.add(Manifest.permission.RECORD_AUDIO)
        return result
    }

    private fun checkPermission(): Boolean
    {
        val permissions = listPermissions()
        var allGet = true
        for(permission in permissions)
        {
            if(ActivityCompat.checkSelfPermission(this, permission) != PackageManager.PERMISSION_GRANTED)
            {
                Log.e(TAG, "permission $permission not granted")
                allGet = false
            }else{
                Log.d(TAG, "permission $permission granted")
            }
        }

        if(!allGet)
        {
            var permissionArray: Array<String> = Array(permissions.size){i: Int -> permissions[i] }
            ActivityCompat.requestPermissions(this, permissionArray, 33)
        }

        return allGet
    }



    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        when(requestCode){
            33 -> {
                for(i in grantResults.indices)
                {
                    if (grantResults[i] != PackageManager.PERMISSION_GRANTED)
                    {
                        Log.e(TAG, "permission ${permissions[i]} not granted")
                    }else{
                        Log.d(TAG, "permission ${permissions[i]} granted")
                    }
                }
//                Observable.fromCallable {
//                    loadVideoFiles(this)
//                }.subscribeOn(Schedulers.io())
//                    .observeOn(AndroidSchedulers.mainThread())
//                    .subscribe {
//                        videoList = it
//                    }
            }
        }
    }


}
