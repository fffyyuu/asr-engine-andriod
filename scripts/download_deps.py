#!/usr/bin/env python3
"""
一键下载 sherpa-onnx 各平台预编译库
运行: python scripts/download_deps.py
"""

import os
import sys
import urllib.request
import tarfile
import shutil

# 配置
SHERPA_VERSION = "v1.12.26"
BASE_URL = f"https://github.com/k2-fsa/sherpa-onnx/releases/download/{SHERPA_VERSION}"

THIRD_PARTY_DIR = os.path.join(os.path.dirname(__file__), "..", "third_party", "sherpa-onnx")

# 平台配置: (目录名, 文件名后缀)
PLATFORMS = {
    "windows-x64": f"sherpa-onnx-{SHERPA_VERSION}-win-x64.tar.bz2",
    "linux-x64": f"sherpa-onnx-{SHERPA_VERSION}-linux-x64.tar.bz2",
    "macos-universal": f"sherpa-onnx-{SHERPA_VERSION}-osx-universal2.tar.bz2",
}


def download_file(url: str, dest: str) -> bool:
    print(f"[下载] {url}")
    print(f"       -> {dest}")
    try:
        urllib.request.urlretrieve(url, dest)
        print(f"[完成] {dest}")
        return True
    except Exception as e:
        print(f"[失败] {e}")
        return False


def extract_tar_bz2(archive: str, extract_to: str):
    print(f"[解压] {archive}")
    with tarfile.open(archive, "r:bz2") as tar:
        tar.extractall(path=extract_to)
    print(f"[完成] 解压到 {extract_to}")


def main():
    os.makedirs(THIRD_PARTY_DIR, exist_ok=True)

    # 获取命令行指定的平台，默认全部
    requested = set(sys.argv[1:]) if len(sys.argv) > 1 else set(PLATFORMS.keys())

    for platform, filename in PLATFORMS.items():
        if platform not in requested:
            continue

        dest_dir = os.path.join(THIRD_PARTY_DIR, platform)
        os.makedirs(dest_dir, exist_ok=True)

        archive_path = os.path.join(THIRD_PARTY_DIR, filename)
        url = f"{BASE_URL}/{filename}"

        if os.path.exists(dest_dir) and any(os.scandir(dest_dir)):
            print(f"[跳过] {platform} 已存在")
            continue

        if not os.path.exists(archive_path):
            if not download_file(url, archive_path):
                continue

        extract_tar_bz2(archive_path, dest_dir)

        # 如果解压后多了一层目录，将其内容上移
        entries = [e for e in os.scandir(dest_dir) if e.is_dir()]
        if len(entries) == 1 and not any(e.is_file() for e in os.scandir(dest_dir)):
            subdir = entries[0].path
            for item in os.scandir(subdir):
                shutil.move(item.path, os.path.join(dest_dir, item.name))
            os.rmdir(subdir)

        # 删除压缩包节省空间
        os.remove(archive_path)
        print(f"[清理] 删除 {archive_path}")

    print("\n[全部完成]")


if __name__ == "__main__":
    main()
