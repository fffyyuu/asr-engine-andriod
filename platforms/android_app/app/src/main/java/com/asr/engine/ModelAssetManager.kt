package com.asr.engine

import android.content.Context
import android.content.res.AssetManager
import java.io.File
import java.io.FileOutputStream
import java.io.IOException

/**
 * 管理 APK assets 中的模型文件
 * 首次启动时自动从 assets 复制到应用私有目录
 */
object ModelAssetManager {

    private const val ASSETS_MODEL_DIR = "asr_models"
    private const val MODEL_SUBDIR = "zipformer-zh-en"

    /**
     * 检查模型是否已就绪（已复制到 files 目录）
     */
    fun isModelReady(context: Context): Boolean {
        val modelDir = File(context.filesDir, "$ASSETS_MODEL_DIR/$MODEL_SUBDIR")
        if (!modelDir.exists()) return false

        // 检查关键文件是否都存在
        val requiredFiles = listOf(
            "encoder-epoch-99-avg-1.onnx",
            "decoder-epoch-99-avg-1.onnx",
            "joiner-epoch-99-avg-1.onnx",
            "tokens.txt"
        )
        return requiredFiles.all { File(modelDir, it).exists() }
    }

    /**
     * 获取模型目录绝对路径
     */
    fun getModelDir(context: Context): String {
        return File(context.filesDir, "$ASSETS_MODEL_DIR/$MODEL_SUBDIR").absolutePath
    }

    /**
     * 从 assets 复制模型到 files 目录
     * @param progress 进度回调 (当前文件数, 总文件数, 当前文件名)
     */
    fun copyModelsFromAssets(
        context: Context,
        progress: (current: Int, total: Int, fileName: String) -> Unit
    ) {
        val assetManager = context.assets
        val destDir = File(context.filesDir, ASSETS_MODEL_DIR)
        if (!destDir.exists()) destDir.mkdirs()

        // 直接硬编码模型文件名，避免 assetManager.list() 在部分设备上遍历失败
        val requiredFiles = listOf(
            "decoder-epoch-99-avg-1.onnx",
            "encoder-epoch-99-avg-1.onnx",
            "joiner-epoch-99-avg-1.onnx",
            "tokens.txt"
        )

        val filesToCopy = requiredFiles.map { fileName ->
            val assetPath = "$ASSETS_MODEL_DIR/$MODEL_SUBDIR/$fileName"
            val destPath = assetPath
            assetPath to destPath
        }

        // 预检：确保每个文件都能在 assets 中打开
        for ((assetPath, _) in filesToCopy) {
            try {
                assetManager.open(assetPath).close()
            } catch (e: IOException) {
                throw IOException("APK assets 中缺少文件: $assetPath", e)
            }
        }

        val total = filesToCopy.size
        filesToCopy.forEachIndexed { index, (assetPath, destPath) ->
            val fileName = assetPath.substringAfterLast("/")
            progress(index + 1, total, fileName)
            // destPath 是相对路径，需要基于 context.filesDir
            val absoluteDestPath = File(context.filesDir, destPath).absolutePath
            copyAssetFile(assetManager, assetPath, absoluteDestPath)
        }
    }

    private fun collectAssetFiles(
        assetManager: AssetManager,
        path: String,
        result: MutableList<Pair<String, String>>
    ) {
        try {
            val list = assetManager.list(path) ?: return
            if (list.isEmpty()) {
                // 是文件
                result.add(path to path)
            } else {
                // 是目录
                for (name in list) {
                    collectAssetFiles(assetManager, "$path/$name", result)
                }
            }
        } catch (e: IOException) {
            e.printStackTrace()
        }
    }

    private fun copyAssetFile(assetManager: AssetManager, assetPath: String, destPath: String) {
        val destFile = File(destPath)
        destFile.parentFile?.mkdirs()

        assetManager.open(assetPath).use { input ->
            FileOutputStream(destFile).use { output ->
                val buffer = ByteArray(8192)
                var bytesRead: Int
                while (input.read(buffer).also { bytesRead = it } != -1) {
                    output.write(buffer, 0, bytesRead)
                }
                output.flush()
            }
        }
    }
}
