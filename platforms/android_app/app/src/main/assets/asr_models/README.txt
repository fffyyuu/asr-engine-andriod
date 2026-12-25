【模型文件放置说明】

把以下 4 个文件放入本目录下的 sherpa-onnx-streaming-zipformer-zh-14M-2023-02-23/ 子目录：

1. encoder-epoch-99-avg-1.onnx  (约 88MB)
2. decoder-epoch-99-avg-1.onnx  (约 14MB)
3. joiner-epoch-99-avg-1.onnx   (约 13MB)
4. tokens.txt                    (约 55KB)

来源：build/out/win_cli/zipformer/（fp32 版本）

这些文件会在 APK 编译时自动打包进 assets，App 首次启动时自动解压到应用私有目录。
