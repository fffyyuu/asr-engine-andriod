package com.asr.engine

/**
 * Android JNI 桥接类
 * 通过 JNI 调用底层 C++ ASR 引擎
 */
class ASRBridge {

    companion object {
        init {
            System.loadLibrary("asr_engine")
        }
    }

    // 回调接口
    interface ASRCallback {
        fun onSentenceResult(text: String, sentenceIndex: Int)
        fun onPartialResult(text: String)
        fun onError(errorMessage: String)
        fun onFinished()
    }

    private var callback: ASRCallback? = null
    private var nativeHandle: Long = 0

    fun setCallback(callback: ASRCallback?) {
        this.callback = callback
    }

    /**
     * 初始化引擎
     * @param modelDir 模型目录绝对路径
     * @return 是否成功
     */
    fun initialize(modelDir: String): Boolean {
        nativeHandle = nativeInitialize(modelDir)
        return nativeHandle != 0L
    }

    /**
     * 使用默认路径初始化
     * 默认: /data/data/<package>/files/asr_models/sherpa-onnx-streaming-zipformer-zh-14M-2023-02-23
     */
    fun initializeWithDefaultModelDir(filesDir: String): Boolean {
        val modelDir = "$filesDir/asr_models/sherpa-onnx-streaming-zipformer-zh-14M-2023-02-23"
        return initialize(modelDir)
    }

    /**
     * 送入 int16 PCM 音频数据
     * @param samples int16 数组，16kHz 单声道
     */
    fun acceptWaveform(samples: ShortArray) {
        if (nativeHandle == 0L) return
        nativeAcceptWaveform(nativeHandle, samples)
        checkEndpoint()
    }

    /**
     * 送入 float PCM 音频数据
     * @param floats float 数组，范围 [-1.0, 1.0]，16kHz 单声道
     */
    fun acceptFloatWaveform(floats: FloatArray) {
        if (nativeHandle == 0L) return
        nativeAcceptFloatWaveform(nativeHandle, floats)
        checkEndpoint()
    }

    /**
     * 标记输入结束（用于文件识别）
     */
    fun inputFinished() {
        if (nativeHandle == 0L) return
        nativeInputFinished(nativeHandle)
        // 获取最后结果
        val text = nativeFinalizeStream(nativeHandle)
        if (text != null && text.isNotEmpty()) {
            callback?.onSentenceResult(text, -1)
        }
        callback?.onFinished()
    }

    /**
     * 释放引擎资源
     */
    fun destroy() {
        if (nativeHandle != 0L) {
            nativeDestroy(nativeHandle)
            nativeHandle = 0
        }
    }

    private fun checkEndpoint() {
        if (nativeHandle == 0L) return
        if (nativeIsEndpoint(nativeHandle)) {
            val text = nativeFinalizeStream(nativeHandle)
            if (text != null && text.isNotEmpty()) {
                callback?.onSentenceResult(text, -1)
            }
        } else {
            val partial = nativeGetPartialResult(nativeHandle)
            if (partial != null && partial.isNotEmpty()) {
                callback?.onPartialResult(partial)
            }
        }
    }

    // ===== Native 方法声明 =====

    private external fun nativeInitialize(modelDir: String): Long
    private external fun nativeDestroy(handle: Long)
    private external fun nativeAcceptWaveform(handle: Long, samples: ShortArray)
    private external fun nativeAcceptFloatWaveform(handle: Long, floats: FloatArray)
    private external fun nativeIsEndpoint(handle: Long): Boolean
    private external fun nativeFinalizeStream(handle: Long): String?
    private external fun nativeGetPartialResult(handle: Long): String?
    private external fun nativeInputFinished(handle: Long)
}
