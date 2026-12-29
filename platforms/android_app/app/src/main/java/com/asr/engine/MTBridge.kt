package com.asr.engine

import android.content.res.AssetManager
import android.util.Log

/**
 * OPUS-MT 中英互译 JNI 桥接类（zh-en / en-zh 两个方向，每个方向一个实例）
 * 模型直接从 APK assets 读取，不拷贝到应用私有目录
 */
class MTBridge {

    companion object {
        const val MODEL_DIR_ZH_EN = "opus_models/zh-en"
        const val MODEL_DIR_EN_ZH = "opus_models/en-zh"
        const val TAG = "ASR_INIT"

        init {
            System.loadLibrary("mt_engine")
        }
    }

    private var nativeHandle: Long = 0

    @Synchronized
    fun isReady(): Boolean = nativeHandle != 0L

    /**
     * 加载翻译模型（首次约 1~3 秒，需在后台线程调用）
     */
    @Synchronized
    fun initialize(assetManager: AssetManager, modelDir: String): Boolean {
        if (nativeHandle != 0L) return true
        val t0 = System.currentTimeMillis()
        nativeHandle = nativeInit(assetManager, modelDir)
        val cost = System.currentTimeMillis() - t0
        if (nativeHandle != 0L) {
            Log.d(TAG, "OPUS-MT[$modelDir] loaded in ${cost}ms, ORT=${nativeOrtVersion()}")
            return true
        }
        Log.e(TAG, "OPUS-MT[$modelDir] load failed in ${cost}ms")
        return false
    }

    /**
     * 翻译单句（需在后台线程调用）
     */
    @Synchronized
    fun translate(text: String): String {
        if (nativeHandle == 0L || text.isBlank()) return ""
        return nativeTranslate(nativeHandle, text) ?: ""
    }

    @Synchronized
    fun destroy() {
        if (nativeHandle != 0L) {
            nativeDestroy(nativeHandle)
            nativeHandle = 0L
        }
    }

    private external fun nativeInit(assetManager: AssetManager, modelDir: String): Long
    private external fun nativeTranslate(handle: Long, text: String): String?
    private external fun nativeDestroy(handle: Long)
    private external fun nativeOrtVersion(): String
}