#!/usr/bin/env python3
"""
下载 SenseVoiceSmall 模型
运行: python scripts/download_model.py
"""

import os
import urllib.request
import tarfile

MODEL_URL = "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-sense-voice-small-2024-08-19.tar.bz2"
ARCHIVE_NAME = "sherpa-onnx-sense-voice-small-2024-08-19.tar.bz2"
MODEL_DIR_NAME = "sherpa-onnx-sense-voice-small"


def main():
    script_dir = os.path.dirname(__file__)
    models_dir = os.path.join(script_dir, "..", "models")
    os.makedirs(models_dir, exist_ok=True)

    archive_path = os.path.join(models_dir, ARCHIVE_NAME)
    model_dir = os.path.join(models_dir, MODEL_DIR_NAME)

    if os.path.exists(model_dir) and any(os.scandir(model_dir)):
        print(f"[跳过] 模型已存在: {model_dir}")
        return

    if not os.path.exists(archive_path):
        print(f"[下载] {MODEL_URL}")
        try:
            urllib.request.urlretrieve(MODEL_URL, archive_path)
            print(f"[完成] 下载到 {archive_path}")
        except Exception as e:
            print(f"[失败] {e}")
            return

    print(f"[解压] {archive_path}")
    try:
        with tarfile.open(archive_path, "r:bz2") as tar:
            tar.extractall(path=models_dir)
        print(f"[完成] 模型解压到 {models_dir}")
        os.remove(archive_path)
        print(f"[清理] 删除压缩包")
    except Exception as e:
        print(f"[失败] {e}")


if __name__ == "__main__":
    main()
