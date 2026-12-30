package com.asr.engine

import android.net.Uri
import android.os.Bundle
import android.provider.OpenableColumns
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.asr.engine.ui.theme.ASREngineTheme
import java.io.DataInputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

class MainActivity : ComponentActivity() {

    private val bridge = ASRBridge()

    // UI 状态
    private val recognizedTextState = mutableStateOf("")
    private val statusTextState = mutableStateOf("就绪")
    private val isProcessingState = mutableStateOf(false)
    private val modelReadyState = mutableStateOf(false)
    private val initProgressState = mutableStateOf(0f)
    private val isInitializingState = mutableStateOf(false)
    // OPUS-MT 翻译（zh-en + en-zh 两个方向各一个实例，按识别文本自动选方向）
    private val mtZhEn = MTBridge()
    private val mtEnZh = MTBridge()
    @Volatile
    private var mtZhEnAvailable = false
    @Volatile
    private var mtEnZhAvailable = false
    private val translatedTextState = mutableStateOf("")
    private val isTranslatingState = mutableStateOf(false)
    private val translationDirState = mutableStateOf("")   // 当前译文方向："中→英" / "英→中" / ""

    // 识别统计
    private var audioDurationSec: Float = 0f
    private var recognitionStartTime: Long = 0L
    private var currentFileName: String = "unknown"

    // 设置弹窗状态
    private val showSettingsState = mutableStateOf(false)
    private val showLicenseState = mutableStateOf(false)
    private val showPrivacyState = mutableStateOf(false)

    // 文件选择器
    private val pickAudioLauncher = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri: Uri? ->
        if (uri != null) {
            processAudioFile(uri)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        // 初始化模型
        initializeModel()

        bridge.setCallback(object : ASRBridge.ASRCallback {
            override fun onSentenceResult(text: String, sentenceIndex: Int) {
                runOnUiThread {
                    recognizedTextState.value += text + "\n"
                }
            }
            override fun onPartialResult(text: String) {
                runOnUiThread {
                    statusTextState.value = "识别中: $text"
                }
            }
            override fun onError(errorMessage: String) {
                runOnUiThread {
                    Toast.makeText(this@MainActivity, errorMessage, Toast.LENGTH_LONG).show()
                    statusTextState.value = "错误: $errorMessage"
                }
            }
            override fun onFinished() {
                val elapsedMs = System.currentTimeMillis() - recognitionStartTime
                // 关键：不能在本线程直接读 recognizedTextState。
                // onSentenceResult 是 runOnUiThread 排队写入的，这里必须同样走 runOnUiThread，
                // 由主线程 FIFO 保证先写后读，否则读到空串会跳过翻译。
                runOnUiThread {
                    isProcessingState.value = false
                    statusTextState.value = "识别完成"
                    val finalText = recognizedTextState.value.trim()
                    // 自动识别语种决定翻译方向：含中文→中→英；否则含英文字母→英→中；其他跳过
                    val direction = detectDirection(finalText)
                    val dirLabel = directionLabel(direction)
                    if (direction.isNotEmpty()) {
                        translationDirState.value = dirLabel
                        isTranslatingState.value = true
                        statusTextState.value = "翻译中（$dirLabel）..."
                    } else {
                        translatedTextState.value = ""
                        translationDirState.value = ""
                        if (finalText.isNotEmpty()) {
                            statusTextState.value = "识别完成（非中文或英文，跳过翻译）"
                        }
                    }

                    // 后台线程：自动翻译，翻译完再保存（含译文）并弹统计
                    Thread {
                        var translated = ""
                        if (direction.isNotEmpty()) {
                            try {
                                translated = translateText(finalText, direction)
                            } catch (e: Exception) {
                                e.printStackTrace()
                            }
                            runOnUiThread {
                                isTranslatingState.value = false
                                translatedTextState.value = translated
                                statusTextState.value = if (translated.isNotEmpty()) {
                                    "识别完成 · 翻译完成"
                                } else {
                                    "识别完成（翻译失败）"
                                }
                            }
                        }
                        val savedPath = saveRecognizedText(currentFileName, finalText, translated, dirLabel)
                        runOnUiThread {
                            showResultDialog(audioDurationSec, elapsedMs, savedPath)
                        }
                    }.start()
                }
            }
        })

        setContent {
            ASREngineTheme {
                Surface(
                    modifier = Modifier.fillMaxSize(),
                    color = MaterialTheme.colorScheme.background
                ) {
                    if (isInitializingState.value) {
                        InitProgressScreen(
                            progress = initProgressState.value,
                            statusText = statusTextState.value
                        )
                    } else {
                        ASRScreen(
                            modelReady = modelReadyState.value,
                            isProcessing = isProcessingState.value,
                            isTranslating = isTranslatingState.value,
                            statusText = statusTextState.value,
                            recognizedText = recognizedTextState.value,
                            translatedText = translatedTextState.value,
                            translationDir = translationDirState.value,
                            onPickFile = { pickAudioFile() },
                            onClear = {
                                recognizedTextState.value = ""
                                translatedTextState.value = ""
                                translationDirState.value = ""
                            },
                            onCopy = {
                                copyToClipboard(
                                    buildCopyText(
                                        recognizedTextState.value,
                                        translatedTextState.value
                                    )
                                )
                            },
                            onSettings = { showSettingsDialog() }
                        )
                    }
                }
            }
        }
    }

    private fun initializeModel() {
        val modelDir = ModelAssetManager.getModelDir(this)
        android.util.Log.d("ASR_INIT", "modelDir=$modelDir, isModelReady=${ModelAssetManager.isModelReady(this)}")

        if (ModelAssetManager.isModelReady(this)) {
            // 模型已存在，直接初始化引擎
            val ready = bridge.initialize(modelDir)
            modelReadyState.value = ready
            if (!ready) {
                statusTextState.value = "模型加载失败"
            }
        } else {
            // 首次启动，从 assets 复制模型
            isInitializingState.value = true
            statusTextState.value = "首次初始化，解压模型中..."

            Thread {
                try {
                    ModelAssetManager.copyModelsFromAssets(this) { current, total, fileName ->
                        runOnUiThread {
                            initProgressState.value = current.toFloat() / total
                            statusTextState.value = "解压中 ($current/$total): $fileName"
                        }
                    }
                    // 复制完成，初始化引擎
                    val modelDir = ModelAssetManager.getModelDir(this)
                    val ready = bridge.initialize(modelDir)
                    runOnUiThread {
                        modelReadyState.value = ready
                        isInitializingState.value = false
                        if (!ready) {
                            statusTextState.value = "模型加载失败"
                        } else {
                            statusTextState.value = "就绪"
                        }
                    }
                } catch (e: Exception) {
                    e.printStackTrace()
                    runOnUiThread {
                        isInitializingState.value = false
                        statusTextState.value = "初始化失败: ${e.message}"
                    }
                }
            }.start()
        }
    }

    private fun pickAudioFile() {
        pickAudioLauncher.launch(arrayOf("audio/wav", "audio/x-wav", "audio/*"))
    }

    private fun processAudioFile(uri: Uri) {
        if (!modelReadyState.value) {
            Toast.makeText(this, "模型未就绪", Toast.LENGTH_SHORT).show()
            return
        }

        isProcessingState.value = true
        recognizedTextState.value = ""
        translatedTextState.value = ""
        translationDirState.value = ""
        isTranslatingState.value = false
        statusTextState.value = "读取文件中..."

        Thread {
            try {
                contentResolver.openInputStream(uri)?.use { stream ->
                    currentFileName = getFileName(uri)
                    val samples = readWavPcm16(stream)

                    if (samples == null) {
                        runOnUiThread {
                            statusTextState.value = "不是有效的 WAV 文件"
                            isProcessingState.value = false
                        }
                        return@Thread
                    }

                    runOnUiThread {
                        audioDurationSec = samples.size / 16000f
                        statusTextState.value = "识别中... ($currentFileName, ${audioDurationSec.toInt()}秒)"
                    }

                    recognitionStartTime = System.currentTimeMillis()

                    // 分块送入引擎，每块 100ms (1600 samples)
                    val chunkSize = 1600
                    var offset = 0
                    while (offset < samples.size) {
                        val end = minOf(offset + chunkSize, samples.size)
                        bridge.acceptWaveform(samples.copyOfRange(offset, end))
                        offset = end
                    }

                    bridge.inputFinished()
                } ?: run {
                    runOnUiThread {
                        statusTextState.value = "无法打开文件"
                        isProcessingState.value = false
                    }
                }
            } catch (e: Exception) {
                e.printStackTrace()
                runOnUiThread {
                    statusTextState.value = "处理失败: ${e.message}"
                    isProcessingState.value = false
                }
            }
        }.start()
    }

    /**
     * 读取 WAV 文件的 16bit PCM 数据
     * 返回 ShortArray（16kHz 单声道），如果解析失败返回 null
     */
    private fun readWavPcm16(stream: java.io.InputStream): ShortArray? {
        val dis = DataInputStream(stream)

        // RIFF header
        val riff = ByteArray(4)
        if (dis.read(riff) != 4 || !riff.contentEquals("RIFF".toByteArray())) return null
        dis.readInt() // file size

        val wave = ByteArray(4)
        if (dis.read(wave) != 4 || !wave.contentEquals("WAVE".toByteArray())) return null

        var sampleRate = 0
        var channels = 0
        var bitsPerSample = 0
        var dataSize = 0

        // 辅助：读 2 字节小端序
        fun readLeShort(): Int {
            val b0 = dis.readByte().toInt() and 0xFF
            val b1 = dis.readByte().toInt() and 0xFF
            return (b1 shl 8) or b0
        }

        // 遍历 chunk
        while (true) {
            val chunkIdBytes = ByteArray(4)
            if (dis.read(chunkIdBytes) != 4) break
            val chunkId = String(chunkIdBytes)
            val chunkSize = Integer.reverseBytes(dis.readInt())

            when (chunkId) {
                "fmt " -> {
                    val fmtCode = readLeShort()
                    channels = readLeShort()
                    sampleRate = Integer.reverseBytes(dis.readInt())
                    dis.readInt() // byte rate
                    dis.readShort() // block align
                    bitsPerSample = readLeShort()
                    // skip extra fmt bytes
                    val extra = chunkSize - 16
                    if (extra > 0) dis.skipBytes(extra)
                }
                "data" -> {
                    dataSize = chunkSize
                    break
                }
                else -> {
                    dis.skipBytes(chunkSize)
                }
            }
        }

        if (dataSize <= 0 || bitsPerSample != 16) return null

        val pcmBytes = ByteArray(dataSize)
        dis.readFully(pcmBytes)

        val shorts = ShortArray(dataSize / 2)
        val bb = ByteBuffer.wrap(pcmBytes).order(ByteOrder.LITTLE_ENDIAN)
        for (i in shorts.indices) {
            shorts[i] = bb.short
        }

        // 如果是立体声，转为单声道
        if (channels == 2) {
            val mono = ShortArray(shorts.size / 2)
            for (i in mono.indices) {
                val l = shorts[i * 2].toInt()
                val r = shorts[i * 2 + 1].toInt()
                mono[i] = ((l + r) / 2).toShort()
            }
            return mono
        }

        return shorts
    }

    private fun getFileName(uri: Uri): String {
        var name = "unknown"
        contentResolver.query(uri, null, null, null, null)?.use { cursor ->
            if (cursor.moveToFirst()) {
                val idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (idx >= 0) name = cursor.getString(idx) ?: name
            }
        }
        return name
    }

    /**
     * 是否包含中文字符
     */
    private fun containsChinese(text: String): Boolean {
        for (ch in text) {
            if (ch.code in 0x4E00..0x9FFF) return true
        }
        return false
    }

    /**
     * 自动判断翻译方向：
     *  - 含中文 → "zh-en"（中→英）
     *  - 不含中文但含英文字母 → "en-zh"（英→中）
     *  - 其他（纯数字/符号等）→ ""（不翻译）
     */
    private fun detectDirection(text: String): String {
        if (text.isEmpty()) return ""
        if (containsChinese(text)) return "zh-en"
        for (ch in text) {
            if (ch in 'A'..'Z' || ch in 'a'..'z') return "en-zh"
        }
        return ""
    }

    private fun directionLabel(direction: String): String = when (direction) {
        "zh-en" -> "中→英"
        "en-zh" -> "英→中"
        else -> ""
    }

    /**
     * 用 OPUS-MT 按 direction 逐行翻译，返回按行拼接的译文
     * 每个方向首次使用时会从 APK assets 加载对应模型（约 1~3 秒）
     */
    /**
     * 用 OPUS-MT 按 direction 翻译，返回译文
     * 每个方向首次使用时会从 APK assets 加载对应模型（约 1~3 秒）
     */
    private fun translateText(text: String, direction: String): String {
        val t0 = System.currentTimeMillis()
        val bridge: MTBridge
        val ready: Boolean
        if (direction == "en-zh") {
            if (!mtEnZhAvailable) {
                mtEnZhAvailable = mtEnZh.initialize(assets, MTBridge.MODEL_DIR_EN_ZH)
            }
            bridge = mtEnZh
            ready = mtEnZhAvailable
        } else {
            if (!mtZhEnAvailable) {
                mtZhEnAvailable = mtZhEn.initialize(assets, MTBridge.MODEL_DIR_ZH_EN)
            }
            bridge = mtZhEn
            ready = mtZhEnAvailable
        }
        if (!ready) return ""
        android.util.Log.d("ASR_INIT", "MT ready($direction), init=${System.currentTimeMillis() - t0}ms")
        val sb = StringBuilder()
        if (direction == "en-zh") {
            // 英译中：ASR 输出是"全大写 + 可能按行断开"的英文，必须先归一化再整句翻译。
            // 逐行翻会把句子切碎；全大写会让 SentencePiece 把单词切成碎片
            // （HELLO→HE|L|LO、SPEECH→SP|EEC|H），译文会崩。
            val merged = text.replace('\n', ' ').replace(Regex("\\s+"), " ").trim()
            val input = normalizeEnglishInput(merged)
            android.util.Log.d("ASR_INIT", "MT input(en-zh): $input")
            if (input.isNotEmpty()) {
                val t = bridge.translate(input)
                if (t.isNotEmpty()) sb.append(t)
            }
        } else {
            for (line in text.split('\n')) {
                val s = line.trim()
                if (s.isEmpty()) continue
                val t = bridge.translate(s)
                if (t.isNotEmpty()) {
                    if (sb.isNotEmpty()) sb.append('\n')
                    sb.append(t)
                }
            }
        }
        android.util.Log.d(
            "ASR_INIT",
            "MT translate($direction) ${text.length} chars -> ${sb.length} chars in ${System.currentTimeMillis() - t0}ms"
        )
        // 英译中：清理 SentencePiece 词边界留下的空格 + 标点全角化
        return if (direction == "en-zh") normalizeChinese(sb.toString()) else sb.toString()
    }

    /**
     * 归一化 ASR 的英文输入：
     * ASR 识别英文时输出全大写（HELLO EVERYONE ...）。OPUS-MT 词表按正常大小写训练，
     * 全大写会导致分词碎裂、译文崩坏。只有在大写字母明显占多数时才转成"句首大写"，
     * 正常大小写的输入（如人工文本、混合场景）原样返回不受影响。
     */
    private fun normalizeEnglishInput(text: String): String {
        var upper = 0
        var lower = 0
        for (ch in text) {
            if (ch in 'A'..'Z') upper++ else if (ch in 'a'..'z') lower++
        }
        if (upper <= lower) return text
        val sb = StringBuilder(text.length)
        var capNext = true
        for (ch in text) {
            sb.append(if (capNext) ch.uppercaseChar() else ch.lowercaseChar())
            capNext = ch == '.' || ch == '?' || ch == '!' || ch == '\n'
        }
        return sb.toString()
    }

    private fun isCjk(c: Char): Boolean {
        val v = c.code
        return v in 0x4E00..0x9FFF || v in 0x3400..0x4DBF ||
                v in 0x3000..0x303F || v in 0xFF00..0xFFEF
    }

    /**
     * 英译中结果后处理：
     *  1) 两个中文字符之间的空格删掉（SentencePiece ▁ 残留），中英混排之间的空格保留
     *  2) 中文上下文里的半角标点 , . ; : ? ! 转成全角
     */
    private fun normalizeChinese(text: String): String {
        if (text.isEmpty()) return text
        val sb = StringBuilder(text.length)
        for (i in text.indices) {
            val ch = text[i]
            val prev = if (sb.isNotEmpty()) sb.last() else ' '
            val next = if (i + 1 < text.length) text[i + 1] else ' '
            val ctxCjk = isCjk(prev) || isCjk(next)
            when (ch) {
                ' ' -> if (!(isCjk(prev) && isCjk(next))) sb.append(ch)
                ',' -> if (ctxCjk) sb.append('，') else sb.append(ch)
                '.' -> if (ctxCjk && !next.isDigit()) sb.append('。') else sb.append(ch)
                ';' -> if (ctxCjk) sb.append('；') else sb.append(ch)
                ':' -> if (ctxCjk) sb.append('：') else sb.append(ch)
                '?' -> if (ctxCjk) sb.append('？') else sb.append(ch)
                '!' -> if (ctxCjk) sb.append('！') else sb.append(ch)
                else -> sb.append(ch)
            }
        }
        var out = sb.toString()
        while (out.startsWith(" 。")) out = out.substring(2)
        return out.trim()
    }

    private fun buildCopyText(text: String, translated: String): String {
        return if (translated.isBlank()) text else "$text\n\n译文:\n$translated"
    }
    private fun copyToClipboard(text: String) {
        val clipboard = getSystemService(CLIPBOARD_SERVICE) as android.content.ClipboardManager
        val clip = android.content.ClipData.newPlainText("识别结果", text)
        clipboard.setPrimaryClip(clip)
        Toast.makeText(this, "已复制到剪贴板", Toast.LENGTH_SHORT).show()
    }

    /**
     * 识别完成后显示统计弹窗
     */
    private fun showResultDialog(audioSec: Float, elapsedMs: Long, savedPath: String?) {
        val rtFactor = if (audioSec > 0) audioSec / (elapsedMs / 1000f) else 0f
        val message = buildString {
            appendLine("音频时长: %.1f 秒".format(audioSec))
            appendLine("识别耗时: %.2f 秒".format(elapsedMs / 1000f))
            appendLine("实时率 (RTF): %.2fx".format(rtFactor))
            if (savedPath != null) {
                appendLine()
                appendLine("已保存到: $savedPath")
            }
            appendLine()
            appendLine("RTF < 1.0x 表示实时识别")
        }
        android.app.AlertDialog.Builder(this)
            .setTitle("识别统计")
            .setMessage(message)
            .setPositiveButton("确定", null)
            .show()
    }

    /**
     * 将识别结果（含译文）保存为同名 .txt 文件到 Download/ASREngine/
     */
    private fun saveRecognizedText(originalFileName: String, text: String, translated: String, dirLabel: String = "中→英"): String? {
        if (text.isBlank() && translated.isBlank()) return null
        val baseName = originalFileName.substringBeforeLast(".", originalFileName)
        val outName = "$baseName.txt"
        val content = buildString {
            append(text)
            if (translated.isNotBlank()) {
                append("\n\n[译文 $dirLabel]\n")
                append(translated)
            }
            append("\n")
        }
        return try {
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.Q) {
                // Android 10+: 使用 MediaStore
                val values = android.content.ContentValues().apply {
                    put(android.provider.MediaStore.Downloads.DISPLAY_NAME, outName)
                    put(android.provider.MediaStore.Downloads.MIME_TYPE, "text/plain")
                    put(android.provider.MediaStore.Downloads.RELATIVE_PATH, "Download/ASREngine")
                }
                val uri = contentResolver.insert(android.provider.MediaStore.Downloads.EXTERNAL_CONTENT_URI, values)
                uri?.let {
                    contentResolver.openOutputStream(it)?.use { out ->
                        out.write(content.toByteArray(Charsets.UTF_8))
                    }
                    "Download/ASREngine/$outName"
                }
            } else {
                // Android 9 及以下
                val dir = java.io.File(android.os.Environment.getExternalStoragePublicDirectory(android.os.Environment.DIRECTORY_DOWNLOADS), "ASREngine")
                if (!dir.exists()) dir.mkdirs()
                val file = java.io.File(dir, outName)
                file.writeText(content, Charsets.UTF_8)
                file.absolutePath
            }
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    /**
     * 显示设置弹窗
     */
    private fun showSettingsDialog() {
        val items = arrayOf("开源许可", "隐私政策", "关于")
        android.app.AlertDialog.Builder(this)
            .setTitle("设置")
            .setItems(items) { _, which ->
                when (which) {
                    0 -> showLicenseDialog()
                    1 -> showPrivacyDialog()
                    2 -> showAboutDialog()
                }
            }
            .setNegativeButton("取消", null)
            .show()
    }

    private fun showLicenseDialog() {
        val licenseText = """
            Apache License 2.0
            ------------------
            sherpa-onnx
            Copyright (c) 2022-2024 Next-gen ASR Company
            Licensed under the Apache License, Version 2.0

            MIT License
            -----------
            ONNX Runtime
            Copyright (c) Microsoft Corporation
            Licensed under the MIT License

            详见: https://github.com/k2-fsa/sherpa-onnx
        """.trimIndent()
        android.app.AlertDialog.Builder(this)
            .setTitle("开源许可")
            .setMessage(licenseText)
            .setPositiveButton("确定", null)
            .show()
    }

    private fun showPrivacyDialog() {
        val privacyText = """
            隐私政策
            --------
            1. 本应用仅在本地处理音频文件，不会上传任何数据到云端服务器。
            2. 识别结果仅保存在用户设备的 Download/ASREngine/ 目录下。
            3. 本应用不需要网络权限，所有 AI 推理均在设备端离线完成。
            4. 我们不会收集、存储或分享用户的任何个人信息。

            如有疑问，请联系开发者。
        """.trimIndent()
        android.app.AlertDialog.Builder(this)
            .setTitle("隐私政策")
            .setMessage(privacyText)
            .setPositiveButton("确定", null)
            .show()
    }

    private fun showAboutDialog() {
        val pkgInfo = packageManager.getPackageInfo(packageName, 0)
        val version = pkgInfo.versionName ?: "1.0.0"
        android.app.AlertDialog.Builder(this)
            .setTitle("关于")
            .setMessage("ASR Engine\n版本: $version\n\n基于 sherpa-onnx 的离线语音识别引擎")
            .setPositiveButton("确定", null)
            .show()
    }

    override fun onDestroy() {
        super.onDestroy()
        bridge.destroy()
        mtZhEn.destroy()
        mtEnZh.destroy()
    }
}

@Composable
fun InitProgressScreen(
    progress: Float,
    statusText: String
) {
    Column(
        modifier = Modifier
            .fillMaxSize()
            .padding(32.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.Center
    ) {
        Text(
            text = "首次启动初始化",
            style = MaterialTheme.typography.headlineSmall,
            fontWeight = FontWeight.Bold
        )
        Spacer(modifier = Modifier.height(16.dp))
        LinearProgressIndicator(
            progress = { progress },
            modifier = Modifier.fillMaxWidth(),
        )
        Spacer(modifier = Modifier.height(8.dp))
        Text(
            text = "${(progress * 100).toInt()}%",
            style = MaterialTheme.typography.bodyMedium
        )
        Spacer(modifier = Modifier.height(8.dp))
        Text(
            text = statusText,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
    }
}

@Composable
fun ASRScreen(
    modelReady: Boolean,
    isProcessing: Boolean,
    isTranslating: Boolean,
    statusText: String,
    recognizedText: String,
    translatedText: String,
    translationDir: String,
    onPickFile: () -> Unit,
    onClear: () -> Unit,
    onCopy: () -> Unit,
    onSettings: () -> Unit
) {
    Column(
        modifier = Modifier
            .fillMaxSize()
            .padding(16.dp)
    ) {
        // 顶部栏：标题 + 设置按钮
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(
                text = "ASR 语音转写",
                style = MaterialTheme.typography.titleLarge,
                fontWeight = FontWeight.Bold
            )
            IconButton(onClick = onSettings) {
                Text(
                    text = "⚙",
                    style = MaterialTheme.typography.titleLarge
                )
            }
        }

        Spacer(modifier = Modifier.height(8.dp))

        // 状态栏
        Card(
            modifier = Modifier.fillMaxWidth(),
            colors = CardDefaults.cardColors(
                containerColor = when {
                    !modelReady -> MaterialTheme.colorScheme.errorContainer
                    isProcessing || isTranslating -> MaterialTheme.colorScheme.primaryContainer
                    else -> MaterialTheme.colorScheme.secondaryContainer
                }
            )
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 16.dp, vertical = 10.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(
                    text = statusText,
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.Medium
                )
                if (isProcessing || isTranslating) {
                    CircularProgressIndicator(
                        modifier = Modifier.size(24.dp),
                        strokeWidth = 2.dp
                    )
                }
            }
        }

        Spacer(modifier = Modifier.height(12.dp))

        // 原文卡片
        Card(
            modifier = Modifier
                .fillMaxWidth()
                .weight(1f)
        ) {
            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .padding(12.dp)
            ) {
                Text(
                    text = "原文",
                    style = MaterialTheme.typography.labelLarge,
                    color = MaterialTheme.colorScheme.primary
                )
                Spacer(modifier = Modifier.height(4.dp))
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .weight(1f)
                ) {
                    if (recognizedText.isEmpty()) {
                        Text(
                            text = "识别结果将显示在这里...",
                            style = MaterialTheme.typography.bodyLarge,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.align(Alignment.Center)
                        )
                    } else {
                        Text(
                            text = recognizedText,
                            modifier = Modifier.verticalScroll(rememberScrollState()),
                            style = MaterialTheme.typography.bodyLarge
                        )
                    }
                }
            }
        }

        Spacer(modifier = Modifier.height(8.dp))

        // 译文卡片（OPUS-MT zh-en / en-zh）
        Card(
            modifier = Modifier
                .fillMaxWidth()
                .weight(1f)
        ) {
            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .padding(12.dp)
            ) {
                Text(
                    text = if (translationDir.isEmpty()) "译文（中↔英）" else "译文（$translationDir）",
                    style = MaterialTheme.typography.labelLarge,
                    color = MaterialTheme.colorScheme.primary
                )
                Spacer(modifier = Modifier.height(4.dp))
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .weight(1f)
                ) {
                    when {
                        isTranslating -> Text(
                            text = "翻译中，请稍候...",
                            style = MaterialTheme.typography.bodyLarge,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            textAlign = TextAlign.Center,
                            modifier = Modifier.align(Alignment.Center)
                        )
                        translatedText.isEmpty() -> Text(
                            text = "识别出中文或英文后自动翻译",
                            style = MaterialTheme.typography.bodyLarge,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            textAlign = TextAlign.Center,
                            modifier = Modifier.align(Alignment.Center)
                        )
                        else -> Text(
                            text = translatedText,
                            modifier = Modifier.verticalScroll(rememberScrollState()),
                            style = MaterialTheme.typography.bodyLarge
                        )
                    }
                }
            }
        }

        Spacer(modifier = Modifier.height(12.dp))

        // 控制按钮
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceEvenly
        ) {
            Button(
                onClick = onClear,
                enabled = (recognizedText.isNotEmpty() || translatedText.isNotEmpty()) && !isProcessing && !isTranslating
            ) {
                Text("清空")
            }

            Button(
                onClick = onPickFile,
                enabled = modelReady && !isProcessing && !isTranslating,
                colors = ButtonDefaults.buttonColors(
                    containerColor = MaterialTheme.colorScheme.primary
                )
            ) {
                Text("选择 WAV 文件")
            }

            Button(
                onClick = onCopy,
                enabled = (recognizedText.isNotEmpty() || translatedText.isNotEmpty()) && !isProcessing && !isTranslating
            ) {
                Text("复制")
            }
        }
    }
}