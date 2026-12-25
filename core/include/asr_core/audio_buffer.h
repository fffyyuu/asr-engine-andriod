#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace asr {

// 统一的音频缓冲区格式：16kHz, 单声道, 16bit PCM
struct AudioBuffer {
    std::vector<int16_t> samples;
    int sample_rate = 16000;

    void append(const int16_t* data, size_t count) {
        samples.insert(samples.end(), data, data + count);
    }

    void clear() {
        samples.clear();
    }

    bool empty() const {
        return samples.empty();
    }

    size_t size() const {
        return samples.size();
    }
};

} // namespace asr
