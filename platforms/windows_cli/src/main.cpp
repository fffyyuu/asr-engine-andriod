#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "asr_core/engine.h"
#include "asr_core/model_manager.h"

#ifdef _WIN32
#include <windows.h>
#endif

// 简单的命令行参数解析
struct Args {
    std::string wav_path;
    std::string model_dir;
    std::string output_path;
    bool show_help = false;
};

static Args parse_args(int argc, char** argv) {
    Args args;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--model") == 0 && i + 1 < argc) {
            args.model_dir = argv[++i];
        } else if (std::strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
            args.output_path = argv[++i];
        } else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            args.show_help = true;
        } else if (args.wav_path.empty()) {
            args.wav_path = argv[i];
        }
    }
    return args;
}

static void print_help(const char* program) {
    std::cout << "Usage: " << program << " <wav_file> [options]\n"
              << "\n"
              << "Options:\n"
              << "  --model <dir>    模型目录路径 (默认: %LOCALAPPDATA%/ASRApp/models/sherpa-onnx-streaming-zipformer-zh-14M-2023-02-23)\n"
              << "  --output <file>  输出文件路径 (默认: 与音频文件同名 .txt)\n"
              << "  --help, -h       显示帮助\n"
              << "\n"
              << "Example:\n"
              << "  " << program << " ./audio.wav\n"
              << "  " << program << " ./audio.wav --model ./models --output result.txt\n";
}

// 简单的标点恢复与断句（规则后处理，零额外模型依赖）
static std::string add_punctuation(const std::string& raw) {
    if (raw.empty()) return raw;

    // 真正的句末语气词 + 句首连接词（避免误断）
    static const char* pauses[] = {
        "呢", "吗", "吧", "啊", "哦", "嗯",
        "所以", "但是", "然后", "接着",
        "首先", "其次", "最后", "总之", "不过",
        "另外", "此外", "而且", "并且",
        "例如", "比如", "因为", "因此", "于是",
        nullptr
    };

    std::string result;
    size_t i = 0;
    size_t last_cut = 0;
    size_t chars_since_cut = 0;

    while (i < raw.size()) {
        // 解析一个 UTF-8 字符
        unsigned char c = raw[i];
        size_t char_len = 1;
        if ((c & 0x80) != 0) {
            if ((c & 0xE0) == 0xC0) char_len = 2;
            else if ((c & 0xF0) == 0xE0) char_len = 3;
            else if ((c & 0xF8) == 0xF0) char_len = 4;
        }
        std::string ch = raw.substr(i, char_len);
        result += ch;
        i += char_len;
        chars_since_cut++;

        // 检查是否需要在此断句
        bool should_cut = false;

        // 1. 超过 35 字强制断句（防止一句到底）
        if (chars_since_cut >= 35) {
            should_cut = true;
        }

        // 2. 遇到停顿词后断句
        for (const char** p = pauses; *p != nullptr; ++p) {
            size_t len = std::strlen(*p);
            if (i >= len && raw.compare(i - len, len, *p) == 0) {
                // 停顿词在句中，后面如果还有内容就断
                if (i < raw.size() - 3) {
                    should_cut = true;
                }
                break;
            }
        }

        if (should_cut && i < raw.size()) {
            result += "。\n";
            chars_since_cut = 0;
            last_cut = i;
        }
    }

    // 句末加句号（检查最后3字节是否为UTF-8句号，或换行符）
    if (!result.empty()) {
        bool ends_with_period = (result.size() >= 3 &&
            result[result.size()-3] == '\xE3' &&
            result[result.size()-2] == '\x80' &&
            result[result.size()-1] == '\x82');
        bool ends_with_newline = (result.back() == '\n');
        if (!ends_with_period && !ends_with_newline) {
            result += "。";
        }
    }

    return result;
}

// WAV 头部解析（支持 LIST/fact 等非标准 chunk）
static bool read_wav_header(std::ifstream& wav, size_t& data_size, float& total_seconds) {
    char header[44];
    if (!wav.read(header, 44)) {
        std::cerr << "[错误] 无法读取 WAV 头部" << std::endl;
        return false;
    }

    if (std::strncmp(header, "RIFF", 4) != 0 || std::strncmp(header + 8, "WAVE", 4) != 0) {
        std::cerr << "[错误] 不是有效的 WAV 文件" << std::endl;
        return false;
    }

    uint16_t audio_format = *reinterpret_cast<uint16_t*>(header + 20);
    uint16_t num_channels = *reinterpret_cast<uint16_t*>(header + 22);
    uint32_t sample_rate = *reinterpret_cast<uint32_t*>(header + 24);
    uint16_t bits_per_sample = *reinterpret_cast<uint16_t*>(header + 34);
    uint32_t fmt_size = *reinterpret_cast<uint32_t*>(header + 16);

    if (audio_format != 1) {
        std::cerr << "[错误] 不支持非 PCM 格式" << std::endl;
        return false;
    }
    if (sample_rate != 16000) {
        std::cerr << "[错误] 采样率必须是 16000 Hz，当前: " << sample_rate << std::endl;
        return false;
    }
    if (num_channels != 1) {
        std::cerr << "[错误] 必须是单声道，当前声道数: " << num_channels << std::endl;
        return false;
    }
    if (bits_per_sample != 16) {
        std::cerr << "[错误] 必须是 16 bit，当前位深: " << bits_per_sample << std::endl;
        return false;
    }

    // 跳过 fmt chunk 数据，查找 data chunk
    size_t pos = 20 + fmt_size;
    wav.seekg(pos, std::ios::beg);

    char chunk_id[4];
    uint32_t chunk_size;
    bool found_data = false;

    while (wav.read(chunk_id, 4) && wav.read(reinterpret_cast<char*>(&chunk_size), 4)) {
        if (std::strncmp(chunk_id, "data", 4) == 0) {
            data_size = chunk_size;
            found_data = true;
            break;
        }
        // 跳过当前 chunk
        wav.seekg(chunk_size, std::ios::cur);
        if (chunk_size % 2 != 0) {
            wav.seekg(1, std::ios::cur);  // 奇数大小补字节
        }
    }

    if (!found_data) {
        std::cerr << "[错误] 未找到 data chunk" << std::endl;
        return false;
    }

    total_seconds = static_cast<float>(data_size) / (16000.0f * sizeof(int16_t));
    return true;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    // Windows 控制台 UTF-8 支持
    SetConsoleOutputCP(CP_UTF8);
#endif

    Args args = parse_args(argc, argv);

    if (args.show_help || args.wav_path.empty()) {
        print_help(argv[0]);
        return args.wav_path.empty() && !args.show_help ? 1 : 0;
    }

    // 确定模型路径
    std::string model_dir = args.model_dir;
    if (model_dir.empty()) {
        model_dir = asr::ModelManager::GetDefaultModelDir();
    }

    std::cout << "========================================\n";
    std::cout << "      离线语音识别 - ASR Engine\n";
    std::cout << "========================================\n";
    std::cout << "模型路径: " << model_dir << "\n";
    std::cout << "音频文件: " << args.wav_path << "\n";
    std::cout << "----------------------------------------\n";

    // 检查模型
    if (!asr::ModelManager::IsModelReady(model_dir)) {
        std::cerr << "\n[错误] 模型未就绪，请先下载模型:\n"
                  << "  python scripts/download_model.py\n"
                  << "或手动下载解压到: " << model_dir << "\n";
        return 1;
    }

    // 打开音频文件
    std::ifstream wav(args.wav_path, std::ios::binary);
    if (!wav) {
        std::cerr << "[错误] 无法打开音频文件: " << args.wav_path << std::endl;
        return 1;
    }

    size_t data_size;
    float total_seconds;
    if (!read_wav_header(wav, data_size, total_seconds)) {
        return 1;
    }

    std::cout << "音频时长: " << total_seconds << " 秒\n";
    std::cout << "----------------------------------------\n";

    // 初始化引擎
    asr::Engine::Config config;
    config.model_dir = model_dir;
    config.language = "zh";
    config.use_itn = true;
    config.sample_rate = 16000;
    config.num_threads = 4;

    asr::Engine engine(config);
    if (!engine.IsReady()) {
        std::cerr << "[错误] 引擎初始化失败" << std::endl;
        return 1;
    }

    // 准备输出文件：未指定则自动生成同名 txt
    std::string output_path = args.output_path;
    if (output_path.empty()) {
        size_t dot_pos = args.wav_path.rfind('.');
        if (dot_pos != std::string::npos) {
            output_path = args.wav_path.substr(0, dot_pos) + ".txt";
        } else {
            output_path = args.wav_path + ".txt";
        }
    }

    std::ofstream out_file;
    out_file.open(output_path, std::ios::out | std::ios::trunc);
    if (!out_file) {
        std::cerr << "[警告] 无法创建输出文件: " << output_path << std::endl;
    }

    // 识别循环
    constexpr size_t CHUNK_SIZE = 16000 * 2;  // 每次读取 1 秒音频 (16000 samples * 2 bytes)
    std::vector<char> buffer(CHUNK_SIZE);
    size_t processed_bytes = 0;
    int sentence_count = 0;
    auto total_start = std::chrono::high_resolution_clock::now();

    std::cout << "开始识别...\n\n";

    while (wav.good()) {
        wav.read(buffer.data(), buffer.size());
        std::streamsize bytes_read = wav.gcount();
        if (bytes_read <= 0) break;

        processed_bytes += bytes_read;
        size_t sample_count = bytes_read / sizeof(int16_t);

        engine.AcceptWaveform(reinterpret_cast<const int16_t*>(buffer.data()), sample_count);

        // 检查端点
        if (engine.IsEndpoint()) {
            auto result = engine.FinalizeStream();
            if (!result.text.empty()) {
                ++sentence_count;
                std::string punctuated = add_punctuation(result.text);
                std::cout << "[" << sentence_count << "] " << punctuated << "\n";
                if (out_file) {
                    out_file << punctuated << "\n";
                }
            }
        }

        // 进度显示
        int percent = static_cast<int>((processed_bytes * 100) / data_size);
        if (percent > 100) percent = 100;

        auto now = std::chrono::high_resolution_clock::now();
        auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - total_start).count();
        float elapsed_sec = elapsed_ms / 1000.0f;
        float processed_sec = processed_bytes / (16000.0f * sizeof(int16_t));
        float speed = (elapsed_sec > 0.01f) ? (processed_sec / elapsed_sec) : 0.0f;

        std::fprintf(stderr, "\r[进度] %3d%% | %.1fs/%.1fs | %.1fx  ",
                     percent, processed_sec, total_seconds, speed);
        std::fflush(stderr);
    }

    std::fprintf(stderr, "\n");

    // 标记输入结束，轮询等待端点和最终结果
    engine.InputFinished();

    std::string last_text;
    bool got_result = false;
    for (int i = 0; i < 500; ++i) {
        auto result = engine.GetResult();
        if (!result.text.empty() && result.text != last_text) {
            last_text = result.text;
        }
        if (engine.IsEndpoint()) {
            auto final_result = engine.FinalizeStream();
            if (!final_result.text.empty()) {
                ++sentence_count;
                std::string punctuated = add_punctuation(final_result.text);
                std::cout << "[" << sentence_count << "] " << punctuated << "\n";
                if (out_file) {
                    out_file << punctuated << "\n";
                }
            }
            got_result = true;
            break;
        }
    }

    // 若端点未触发，强制获取最终完整结果
    if (!got_result) {
        auto final_result = engine.FinalizeStream();
        if (!final_result.text.empty()) {
            ++sentence_count;
            std::string punctuated = add_punctuation(final_result.text);
            std::cout << "[" << sentence_count << "] " << punctuated << "\n";
            if (out_file) {
                out_file << punctuated << "\n";
            }
        }
    }

    auto total_end = std::chrono::high_resolution_clock::now();
    auto total_ms = std::chrono::duration_cast<std::chrono::milliseconds>(total_end - total_start).count();
    float total_elapsed_sec = total_ms / 1000.0f;
    float rtf = (total_elapsed_sec > 0) ? (total_elapsed_sec / total_seconds) : 0.0f;

    std::cout << "\n========================================\n";
    std::cout << "识别完成\n";
    std::cout << "----------------------------------------\n";
    std::cout << "总句数:     " << sentence_count << "\n";
    std::cout << "音频时长:   " << total_seconds << " 秒\n";
    std::cout << "处理耗时:   " << total_elapsed_sec << " 秒\n";
    std::cout << "RTF:        " << rtf << "\n";
    std::cout << "========================================\n";

    if (out_file) {
        out_file.close();
        std::cout << "\n结果已保存到: " << output_path << "\n";
    }

    return 0;
}
