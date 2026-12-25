#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <cstdint>
#include <cstring>

namespace asr {

// WAV 文件头部结构
#pragma pack(push, 1)
struct WavHeader {
    char riff[4];           // "RIFF"
    uint32_t file_size;     // 文件大小 - 8
    char wave[4];           // "WAVE"
    char fmt[4];            // "fmt "
    uint32_t fmt_size;      // 16 for PCM
    uint16_t audio_format;  // 1 for PCM
    uint16_t num_channels;  // 1 for mono
    uint32_t sample_rate;   // 16000
    uint32_t byte_rate;     // sample_rate * num_channels * bits_per_sample / 8
    uint16_t block_align;   // num_channels * bits_per_sample / 8
    uint16_t bits_per_sample; // 16
};
#pragma pack(pop)

class WavReader {
public:
    struct Info {
        uint32_t sample_rate = 0;
        uint16_t num_channels = 0;
        uint16_t bits_per_sample = 0;
        size_t total_samples = 0;  // 每个声道的采样数
        size_t data_offset = 0;    // 数据起始偏移
        size_t data_size = 0;      // 数据字节数
    };

    static bool ReadHeader(std::ifstream& file, Info& info) {
        WavHeader header;
        file.seekg(0, std::ios::beg);
        if (!file.read(reinterpret_cast<char*>(&header), sizeof(header))) {
            std::cerr << "[WavReader] 无法读取 WAV 头部" << std::endl;
            return false;
        }

        if (std::strncmp(header.riff, "RIFF", 4) != 0 ||
            std::strncmp(header.wave, "WAVE", 4) != 0) {
            std::cerr << "[WavReader] 不是有效的 WAV 文件" << std::endl;
            return false;
        }

        if (header.audio_format != 1) {
            std::cerr << "[WavReader] 不支持非 PCM 格式: " << header.audio_format << std::endl;
            return false;
        }

        // 查找 data chunk（跳过其他 chunk，如 LIST、fact 等）
        char chunk_id[4];
        uint32_t chunk_size;
        size_t data_offset = sizeof(WavHeader);
        bool found_data = false;

        // 如果 fmt chunk 后面不是 data，需要遍历
        while (file.read(chunk_id, 4) && file.read(reinterpret_cast<char*>(&chunk_size), 4)) {
            if (std::strncmp(chunk_id, "data", 4) == 0) {
                info.data_size = chunk_size;
                info.data_offset = data_offset + 8; // +8 是 chunk_id 和 chunk_size 的大小
                found_data = true;
                break;
            }
            // 跳过当前 chunk
            file.seekg(chunk_size, std::ios::cur);
            data_offset += 8 + chunk_size;
            // 如果 chunk_size 是奇数，需要补一个字节
            if (chunk_size % 2 != 0) {
                file.seekg(1, std::ios::cur);
                data_offset += 1;
            }
        }

        if (!found_data) {
            std::cerr << "[WavReader] 未找到 data chunk" << std::endl;
            return false;
        }

        info.sample_rate = header.sample_rate;
        info.num_channels = header.num_channels;
        info.bits_per_sample = header.bits_per_sample;
        info.total_samples = info.data_size / (header.num_channels * header.bits_per_sample / 8);

        return true;
    }

    static bool ValidateFormat(const Info& info) {
        if (info.sample_rate != 16000) {
            std::cerr << "[WavReader] 采样率不匹配: " << info.sample_rate
                      << " Hz，需要 16000 Hz" << std::endl;
            return false;
        }
        if (info.num_channels != 1) {
            std::cerr << "[WavReader] 声道数不匹配: " << info.num_channels
                      << "，需要单声道(1)" << std::endl;
            return false;
        }
        if (info.bits_per_sample != 16) {
            std::cerr << "[WavReader] 位深不匹配: " << info.bits_per_sample
                      << " bit，需要 16 bit" << std::endl;
            return false;
        }
        return true;
    }

    // 读取整个 WAV 文件的 PCM 数据到 vector<int16_t>
    static bool ReadAll(const std::string& filepath, std::vector<int16_t>& out_samples) {
        std::ifstream file(filepath, std::ios::binary);
        if (!file) {
            std::cerr << "[WavReader] 无法打开文件: " << filepath << std::endl;
            return false;
        }

        Info info;
        if (!ReadHeader(file, info)) {
            return false;
        }

        if (!ValidateFormat(info)) {
            return false;
        }

        out_samples.resize(info.total_samples);
        file.seekg(info.data_offset, std::ios::beg);
        file.read(reinterpret_cast<char*>(out_samples.data()), info.data_size);

        if (!file) {
            std::cerr << "[WavReader] 读取 PCM 数据失败" << std::endl;
            return false;
        }

        return true;
    }

    // 仅读取文件信息，不读取数据
    static bool GetInfo(const std::string& filepath, Info& info) {
        std::ifstream file(filepath, std::ios::binary);
        if (!file) {
            std::cerr << "[WavReader] 无法打开文件: " << filepath << std::endl;
            return false;
        }
        return ReadHeader(file, info);
    }
};

} // namespace asr
