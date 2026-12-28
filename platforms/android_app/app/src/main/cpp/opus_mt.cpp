// OPUS-MT 离线翻译（中英互译，int8 量化版，ONNX Runtime C++，arm64）
// 依赖 pkg_dir 下: tokenizer.bin embed_int8.bin embed_scale.bin
//   encoder_model_int8.onnx decoder_model_int8.onnx decoder_with_past_model_int8.onnx
// 用法: ./opus_mt <pkg_dir> [--max-len 128] [--dump-ids] [--file cases.txt] [text...]
//       --dump-ids 只做分词/还原，不加载模型（用于和 Python 对拍）
//       不传 text/--file 时从 stdin 按行读取
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>
#include <memory>
#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <fstream>
#include <iostream>
#include <chrono>
#include "onnxruntime_cxx_api.h"
#include "opus_mt.h"
static const char* SQ = "\xE2\x96\x81";          // ▁ (U+2581)
static const int EOS_ID = 0;
static const int UNK_ID = 1;
static const int PAD_ID = 65000;
static const int HIDDEN = 512;
static const int LAYERS = 6;
static const int HEADS = 8;
static const int HEAD_DIM = 64;
static const int VOCAB = 65001;

// ======================= 分词器（与 Python 仿真 100% 对齐） =======================
struct Tokenizer {
    std::vector<uint32_t> trie;                    // darts double-array (precompiled_charsmap)
    std::string pool;                              // 归一化字符串池（\0 分隔）
    std::unordered_map<std::string, float> pieces; // NORMAL piece -> score
    std::unordered_map<std::string, int> vocab_map;// token -> id
    std::vector<std::string> id2tok;               // id -> token
    int max_klen = 0;
    double unk_score = 0.0;
    bool add_dummy_prefix = true;
    bool remove_extra_ws = true;
    bool escape_ws = true;

	    // 顺序读取内存 buffer 的小工具（替代原来的 ifstream）
    struct MemReader {
        const unsigned char* p;
        size_t n;
        size_t pos;
        bool readBytes(void* dst, size_t len) {
            if (pos + len > n) return false;
            if (len) memcpy(dst, p + pos, len);
            pos += len;
            return true;
        }
        bool u16(uint16_t& v) {
            if (pos + 2 > n) return false;
            v = (uint16_t)(p[pos] | (p[pos + 1] << 8));
            pos += 2;
            return true;
        }
        bool u32(uint32_t& v) {
            if (pos + 4 > n) return false;
            v = (uint32_t)p[pos] | ((uint32_t)p[pos + 1] << 8) |
                ((uint32_t)p[pos + 2] << 16) | ((uint32_t)p[pos + 3] << 24);
            pos += 4;
            return true;
        }
        bool f32(float& v) {
            uint32_t u;
            if (!u32(u)) return false;
            memcpy(&v, &u, 4);
            return true;
        }
        bool f64(double& v) {
            if (pos + 8 > n) return false;
            uint64_t u = 0;
            for (int i = 7; i >= 0; --i) u = (u << 8) | p[pos + i];
            pos += 8;
            memcpy(&v, &u, 8);
            return true;
        }
    };

    bool loadFromMemory(const uint8_t* data, size_t size) {
        MemReader r{data, size, 0};
        char magic[4];
        if (!r.readBytes(magic, 4) || memcmp(magic, "OPM1", 4) != 0) return false;
        uint32_t flags, mk, tb, pb, np, nv;
        if (!r.u32(flags) || !r.u32(mk) || !r.u32(tb) || !r.u32(pb) ||
            !r.u32(np) || !r.u32(nv) || !r.f64(unk_score)) return false;
        add_dummy_prefix = (flags & 1) != 0;
        remove_extra_ws = (flags & 2) != 0;
        escape_ws = (flags & 4) != 0;
        max_klen = (int)mk;
        if (tb % 4 != 0) return false;
        trie.resize(tb / 4);
        if (tb && !r.readBytes(trie.data(), tb)) return false;
        pool.resize(pb);
        if (pb && !r.readBytes(&pool[0], pb)) return false;
        pieces.reserve((size_t)np * 2);
        for (uint32_t i = 0; i < np; ++i) {
            uint16_t len; float sc;
            if (!r.u16(len)) return false;
            std::string s; s.resize(len);
            if (len && !r.readBytes(&s[0], len)) return false;
            if (!r.f32(sc)) return false;
            pieces[s] = sc;
        }
        id2tok.resize(nv);
        vocab_map.reserve((size_t)nv * 2);
        for (uint32_t i = 0; i < nv; ++i) {
            uint16_t len;
            if (!r.u16(len)) return false;
            std::string s; s.resize(len);
            if (len && !r.readBytes(&s[0], len)) return false;
            id2tok[i] = s;
            vocab_map[s] = (int)i;
        }
        return !trie.empty();
    }

    // ---- darts double-array 位布局 ----
    static uint32_t HasLeaf(uint32_t u) { return ((u >> 8) & 1u); }
    static uint32_t Value(uint32_t u) { return u & 0x7FFFFFFFu; }
    static uint32_t Label(uint32_t u) { return u & 0x800000FFu; }
    static uint32_t Offset(uint32_t u) { return (u >> 10) << ((u & 512u) >> 6); }

    bool prefix_match(const std::string& b, size_t pos, std::string& out, size_t& consumed) const {
        const std::vector<uint32_t>& U = trie;
        uint32_t node_pos = 0;
        uint32_t unit = U[0];
        node_pos ^= Offset(unit);
        int best_v = -1;
        size_t best_len = 0;
        size_t n = b.size();
        for (size_t i = pos; i < n; ++i) {
            unsigned char c = (unsigned char)b[i];
            node_pos ^= (uint32_t)c;
            if (node_pos >= U.size()) break;
            unit = U[node_pos];
            if (Label(unit) != (uint32_t)c) break;
            node_pos ^= Offset(unit);
            if (HasLeaf(unit)) {
                if (node_pos >= U.size()) break;
                best_v = (int)Value(U[node_pos]);
                best_len = i - pos + 1;
            }
        }
        if (best_len == 0) return false;
        if (best_v < 0 || (size_t)best_v >= pool.size()) return false;
        size_t z = (size_t)best_v;
        while (z < pool.size() && pool[z] != '\0') ++z;
        out.assign(pool.data() + best_v, z - (size_t)best_v);
        consumed = best_len;
        return true;
    }

    static size_t one_char_len(const std::string& b, size_t pos) {
        unsigned char c = (unsigned char)b[pos];
        size_t l = (c < 0x80) ? 1 : (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : 4;
        size_t rem = b.size() - pos;
        return l < rem ? l : rem;
    }

    std::string normalize(const std::string& b) const {
        size_t n = b.size(), pos = 0;
        if (remove_extra_ws) {
            while (pos < n) {
                std::string out; size_t cl = 0;
                if (!prefix_match(b, pos, out, cl)) {
                    size_t l = one_char_len(b, pos);
                    if (!(l == 1 && b[pos] == ' ')) break;
                    pos += l;
                } else {
                    if (out != " ") break;
                    pos += cl;
                }
            }
        }
        if (pos >= n) return std::string();
        std::string res;
        if (add_dummy_prefix) res += SQ;
        bool is_prev_space = remove_extra_ws;
        while (pos < n) {
            std::string sp; size_t cl = 0;
            if (!prefix_match(b, pos, sp, cl)) {
                size_t l = one_char_len(b, pos);
                sp.assign(b, pos, l);
                cl = l;
            }
            if (is_prev_space) {
                size_t k = 0;
                while (k < sp.size() && sp[k] == ' ') ++k;
                if (k) sp.erase(0, k);
            }
            if (!sp.empty()) {
                is_prev_space = (sp[sp.size() - 1] == ' ');
                if (escape_ws) {
                    std::string t;
                    t.reserve(sp.size() + 8);
                    for (size_t k = 0; k < sp.size(); ++k) {
                        if (sp[k] == ' ') t += SQ;
                        else t += sp[k];
                    }
                    res += t;
                } else {
                    res += sp;
                }
            }
            pos += cl;
        }
        const size_t sl = strlen(SQ);
        if (remove_extra_ws) {
            while (res.size() >= sl && res.compare(res.size() - sl, sl, SQ) == 0)
                res.resize(res.size() - sl);
        }
        return res;
    }

    static bool valid_utf8(const std::string& b, size_t pos, size_t len) {
        size_t end = pos + len;
        if (end > b.size()) return false;
        size_t i = pos;
        while (i < end) {
            unsigned char c = (unsigned char)b[i];
            if (c < 0x80) { ++i; continue; }
            size_t need = 0; uint32_t cp = 0;
            if ((c & 0xE0) == 0xC0) { need = 1; cp = c & 0x1F; }
            else if ((c & 0xF0) == 0xE0) { need = 2; cp = c & 0x0F; }
            else if ((c & 0xF8) == 0xF0) { need = 3; cp = c & 0x07; }
            else return false;
            if (i + need >= end) return false;
            for (size_t k = 1; k <= need; ++k) {
                unsigned char cc = (unsigned char)b[i + k];
                if ((cc & 0xC0) != 0x80) return false;
                cp = (cp << 6) | (cc & 0x3F);
            }
            if (need == 1 && cp < 0x80) return false;
            if (need == 2 && cp < 0x800) return false;
            if (need == 3 && cp < 0x10000) return false;
            if (cp > 0x10FFFF) return false;
            if (cp >= 0xD800 && cp <= 0xDFFF) return false;
            i += need + 1;
        }
        return true;
    }

    int lookup_vocab(const std::string& t) const {
        std::unordered_map<std::string, int>::const_iterator it = vocab_map.find(t);
        return it == vocab_map.end() ? UNK_ID : it->second;
    }

    std::vector<int64_t> encode(const std::string& input) const {
        std::string text = input;
        std::string code; bool has_code = false;
        if (text.size() >= 2 && text[0] == '>' && text[1] == '>') {
            size_t nl = text.find('\n');
            std::string seg = (nl == std::string::npos) ? text : text.substr(0, nl);
            size_t j = seg.rfind("<<");
            if (j != std::string::npos && j >= 3) {
                code = text.substr(0, j + 2);
                text = text.substr(j + 2);
                has_code = true;
            }
        }
        std::string nb = normalize(text);
        size_t n = nb.size();
        std::vector<int64_t> ids;
        if (has_code) ids.push_back((int64_t)lookup_vocab(code));
        if (n > 0) {
            const double NEG = -1e30;
            std::vector<double> dp(n + 1, NEG);
            struct Back { int prev; bool is_unk; };
            std::vector<Back> back(n + 1, Back{0, false});
            dp[0] = 0.0;
            for (size_t pos = 0; pos < n; ++pos) {
                double base = dp[pos];
                if (base <= NEG / 2) continue;
                bool matched = false;
                size_t maxl = (size_t)max_klen < (n - pos) ? (size_t)max_klen : (n - pos);
                for (size_t l = 1; l <= maxl; ++l) {
                    if (!valid_utf8(nb, pos, l)) continue;
                    std::unordered_map<std::string, float>::const_iterator it =
                        pieces.find(nb.substr(pos, l));
                    if (it != pieces.end()) {
                        matched = true;
                        double sc = base + (double)it->second;
                        if (sc > dp[pos + l]) {
                            dp[pos + l] = sc;
                            back[pos + l] = Back{(int)pos, false};
                        }
                    }
                }
                if (!matched) {
                    size_t l = one_char_len(nb, pos);
                    double sc = base + unk_score;
                    if (sc > dp[pos + l]) {
                        dp[pos + l] = sc;
                        back[pos + l] = Back{(int)pos, true};
                    }
                }
            }
            struct Seg { int s, e; bool unk; };
            std::vector<Seg> segs;
            int p = (int)n;
            while (p > 0) {
                Back kb = back[p];
                segs.push_back(Seg{kb.prev, p, kb.is_unk});
                p = kb.prev;
            }
            std::reverse(segs.begin(), segs.end());
            size_t i = 0;
            while (i < segs.size()) {
                if (!segs[i].unk) {
                    ids.push_back((int64_t)lookup_vocab(
                        nb.substr((size_t)segs[i].s, (size_t)(segs[i].e - segs[i].s))));
                    ++i;
                } else {
                    size_t j = i;
                    while (j + 1 < segs.size() && segs[j + 1].unk) ++j;
                    ids.push_back((int64_t)lookup_vocab(
                        nb.substr((size_t)segs[i].s, (size_t)(segs[j].e - segs[i].s))));
                    i = j + 1;
                }
            }
        }
        ids.push_back(EOS_ID);
        return ids;
    }

    std::string decode(const std::vector<int64_t>& ids) const {
        std::string s;
        for (size_t i = 0; i < ids.size(); ++i) {
            int64_t id = ids[i];
            if (id == EOS_ID || id == UNK_ID || id == PAD_ID) continue;
            if (id >= 0 && id < (int64_t)id2tok.size()) s += id2tok[(size_t)id];
            else s += "<unk>";
        }
        std::string out;
        out.reserve(s.size());
        const size_t sl = strlen(SQ);
        for (size_t i = 0; i < s.size();) {
            if (i + sl <= s.size() && s.compare(i, sl, SQ) == 0) {
                out += ' ';
                i += sl;
            } else {
                out += s[i];
                ++i;
            }
        }
        size_t a = 0, b = out.size();
        while (a < b && std::isspace((unsigned char)out[a])) ++a;
        while (b > a && std::isspace((unsigned char)out[b - 1])) --b;
        return out.substr(a, b - a);
    }
};

// ======================= 嵌入表（int8 + 每行 scale，已含 ×√512） =======================
struct Embedding {
    std::vector<int8_t> q;
    std::vector<float> scale;

    bool load(opusmt::AssetReader& reader, const std::string& dir) {
        std::string buf;
        if (!reader.readWhole(dir + "/embed_int8.bin", buf)) return false;
        if (buf.size() != (size_t)VOCAB * HIDDEN) return false;
        q.resize((size_t)VOCAB * HIDDEN);
        memcpy(q.data(), buf.data(), q.size());
        buf.clear(); buf.shrink_to_fit();

        if (!reader.readWhole(dir + "/embed_scale.bin", buf)) return false;
        if (buf.size() != (size_t)VOCAB * sizeof(float)) return false;
        scale.resize(VOCAB);
        memcpy(scale.data(), buf.data(), scale.size() * sizeof(float));
        return true;
    }

    void lookup(const std::vector<int64_t>& ids, std::vector<float>& out) const {
        out.resize(ids.size() * (size_t)HIDDEN);
        for (size_t t = 0; t < ids.size(); ++t) {
            int64_t id = ids[t];
            if (id < 0 || id >= VOCAB) id = UNK_ID;
            const float s = scale[(size_t)id];
            const int8_t* src = q.data() + (size_t)id * HIDDEN;
            float* dst = out.data() + t * (size_t)HIDDEN;
            for (int j = 0; j < HIDDEN; ++j) dst[j] = (float)src[j] * s;
        }
    }
};

// ======================= 工具函数 =======================
static bool ParsePresent(const std::string& nm, int& layer, std::string& kind) {
    if (nm.size() <= 8 || nm.compare(0, 8, "present.") != 0) return false;
    size_t dot = nm.find('.', 8);
    if (dot == std::string::npos) return false;
    layer = atoi(nm.substr(8, dot - 8).c_str());
    kind = nm.substr(dot + 1);
    return layer >= 0 && layer < LAYERS;
}

static bool ParsePast(const std::string& nm, int& layer, std::string& kind) {
    static const char* PFX = "past_key_values.";
    const size_t pl = strlen(PFX);
    if (nm.size() <= pl || nm.compare(0, pl, PFX) != 0) return false;
    size_t dot = nm.find('.', pl);
    if (dot == std::string::npos) return false;
    layer = atoi(nm.substr(pl, dot - pl).c_str());
    kind = nm.substr(dot + 1);
    return layer >= 0 && layer < LAYERS;
}

static int ArgmaxLogits(Ort::Value& v) {
    size_t cnt = v.GetTensorTypeAndShapeInfo().GetElementCount();
    const float* p = v.GetTensorData<float>();
    size_t best = 0;
    float bv = p[0];
    for (size_t i = 1; i < cnt; ++i) {
        if (p[i] > bv) { bv = p[i]; best = i; }
    }
    return (int)best;
}

static std::vector<float> CopyTensorF(Ort::Value& v) {
    size_t cnt = v.GetTensorTypeAndShapeInfo().GetElementCount();
    const float* p = v.GetTensorData<float>();
    return std::vector<float>(p, p + cnt);
}

static bool SameNameSet(std::vector<std::string> a, std::vector<std::string> b) {
    if (a.size() != b.size()) return false;
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    return a == b;
}

// ORT 1.17.1 没有 Session::GetInputNames()，用 GetInputNameAllocated 拼出来
static std::vector<std::string> GetInputNames17(const Ort::Session& s) {
    std::vector<std::string> names;
    Ort::AllocatorWithDefaultOptions alloc;
    size_t n = s.GetInputCount();
    for (size_t i = 0; i < n; ++i) {
        auto name = s.GetInputNameAllocated(i, alloc);
        names.emplace_back(name.get());
    }
    return names;
}

// ORT 1.17.1 的 Session 同样没有 GetOutputNames()，用 GetOutputNameAllocated 拼出来
static std::vector<std::string> GetOutputNames17(const Ort::Session& s) {
    std::vector<std::string> names;
    Ort::AllocatorWithDefaultOptions alloc;
    size_t n = s.GetOutputCount();
    for (size_t i = 0; i < n; ++i) {
        auto name = s.GetOutputNameAllocated(i, alloc);
        names.emplace_back(name.get());
    }
    return names;
}
// ======================= ONNX Runtime 三张图推理 =======================
struct Runtime {
    Ort::Env env;
    Ort::SessionOptions opts;
    Ort::MemoryInfo mem;
    std::unique_ptr<Ort::Session> s_enc, s_dec, s_past;
    std::vector<std::string> dec_out_names, past_out_names, past_in_names;
    std::vector<const char*> dec_out_c, past_out_c, past_in_c;

    Runtime(const std::string& enc_model, const std::string& dec_model, const std::string& past_model)
        : env(ORT_LOGGING_LEVEL_WARNING, "opus_mt"),
          mem(Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault)) {
        opts.SetIntraOpNumThreads(2);
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        s_enc.reset(new Ort::Session(env, enc_model.data(), enc_model.size(), opts));
        s_dec.reset(new Ort::Session(env, dec_model.data(), dec_model.size(), opts));
        s_past.reset(new Ort::Session(env, past_model.data(), past_model.size(), opts));

        // 输入名核对（顺序按模型实际顺序写死在 greedy 中）
        const char* enc_in[] = {"input_ids", "attention_mask", "inputs_embeds"};
        const char* dec_in[] = {"encoder_attention_mask", "input_ids", "encoder_hidden_states", "inputs_embeds"};
        if (!SameNameSet(GetInputNames17(*s_enc), std::vector<std::string>(enc_in, enc_in + 3)))
            throw std::runtime_error("encoder input names unexpected");
        if (!SameNameSet(GetInputNames17(*s_dec), std::vector<std::string>(dec_in, dec_in + 4)))
            throw std::runtime_error("decoder input names unexpected");

        past_in_names.push_back("encoder_attention_mask");
        past_in_names.push_back("input_ids");
        for (int i = 0; i < LAYERS; ++i) {
            char buf[96];
            snprintf(buf, sizeof(buf), "past_key_values.%d.decoder.key", i); past_in_names.push_back(buf);
            snprintf(buf, sizeof(buf), "past_key_values.%d.decoder.value", i); past_in_names.push_back(buf);
            snprintf(buf, sizeof(buf), "past_key_values.%d.encoder.key", i); past_in_names.push_back(buf);
            snprintf(buf, sizeof(buf), "past_key_values.%d.encoder.value", i); past_in_names.push_back(buf);
        }
        past_in_names.push_back("inputs_embeds");
        if (!SameNameSet(GetInputNames17(*s_past), past_in_names))
            throw std::runtime_error("decoder_with_past input names unexpected");

        dec_out_names = GetOutputNames17(*s_dec);
        past_out_names = GetOutputNames17(*s_past);
        for (size_t i = 0; i < dec_out_names.size(); ++i) dec_out_c.push_back(dec_out_names[i].c_str());
        for (size_t i = 0; i < past_out_names.size(); ++i) past_out_c.push_back(past_out_names[i].c_str());
        for (size_t i = 0; i < past_in_names.size(); ++i) past_in_c.push_back(past_in_names[i].c_str());
    }

    std::vector<int64_t> greedy(const Tokenizer& tok, const Embedding& emb,
                                const std::string& text, int max_len) {
        std::vector<int64_t> ids = tok.encode(text);
        int S = (int)ids.size();
        std::vector<int64_t> mask((size_t)S, 1);
        std::vector<float> embeds;
        emb.lookup(ids, embeds);
        int64_t shp_ids[2] = {1, S};
        int64_t shp_emb[3] = {1, S, HIDDEN};

        // 1) encoder
        const char* enc_in_names[] = {"input_ids", "attention_mask", "inputs_embeds"};
        const char* enc_out_names[] = {"last_hidden_state"};
        std::vector<Ort::Value> enc_ins;
        enc_ins.push_back(Ort::Value::CreateTensor<int64_t>(mem, ids.data(), ids.size(), shp_ids, 2));
        enc_ins.push_back(Ort::Value::CreateTensor<int64_t>(mem, mask.data(), mask.size(), shp_ids, 2));
        enc_ins.push_back(Ort::Value::CreateTensor<float>(mem, embeds.data(), embeds.size(), shp_emb, 3));
        std::vector<Ort::Value> enc_outs = s_enc->Run(
            Ort::RunOptions{nullptr}, enc_in_names, enc_ins.data(), enc_ins.size(), enc_out_names, 1);
        std::vector<float> enc_hidden = CopyTensorF(enc_outs[0]);
        int64_t shp_enc[3] = {1, S, HIDDEN};

        // 2) decoder 第一步（输入 = pad 65000，得到第一个词 + 24 个 present）
        std::vector<int64_t> first_id(1, PAD_ID);
        std::vector<float> first_emb;
        emb.lookup(first_id, first_emb);
        int64_t shp_d1[2] = {1, 1};
        int64_t shp_e1[3] = {1, 1, HIDDEN};
        const char* dec_in_names[] = {"encoder_attention_mask", "input_ids", "encoder_hidden_states", "inputs_embeds"};
        std::vector<Ort::Value> dec_ins;
        dec_ins.push_back(Ort::Value::CreateTensor<int64_t>(mem, mask.data(), mask.size(), shp_ids, 2));
        dec_ins.push_back(Ort::Value::CreateTensor<int64_t>(mem, first_id.data(), first_id.size(), shp_d1, 2));
        dec_ins.push_back(Ort::Value::CreateTensor<float>(mem, enc_hidden.data(), enc_hidden.size(), shp_enc, 3));
        dec_ins.push_back(Ort::Value::CreateTensor<float>(mem, first_emb.data(), first_emb.size(), shp_e1, 3));
        std::vector<Ort::Value> dec_outs = s_dec->Run(
            Ort::RunOptions{nullptr}, dec_in_names, dec_ins.data(), dec_ins.size(),
            dec_out_c.data(), dec_out_c.size());

        std::vector<std::vector<float>> dec_k(LAYERS), dec_v(LAYERS), enc_k(LAYERS), enc_v(LAYERS);
        int nxt = -1;
        for (size_t k = 0; k < dec_out_names.size(); ++k) {
            const std::string& nm = dec_out_names[k];
            if (nm == "logits") { nxt = ArgmaxLogits(dec_outs[k]); continue; }
            int layer = -1; std::string kind;
            if (ParsePresent(nm, layer, kind)) {
                if (kind == "decoder.key") dec_k[layer] = CopyTensorF(dec_outs[k]);
                else if (kind == "decoder.value") dec_v[layer] = CopyTensorF(dec_outs[k]);
                else if (kind == "encoder.key") enc_k[layer] = CopyTensorF(dec_outs[k]);
                else if (kind == "encoder.value") enc_v[layer] = CopyTensorF(dec_outs[k]);
            }
        }
        int dec_len = 1;

        // 3) 贪心循环：每步只送 1 个新 token + 上一步 KV
        std::vector<int64_t> out_ids;
        while (nxt >= 0 && nxt != EOS_ID && (int)out_ids.size() < max_len) {
            out_ids.push_back(nxt);
            std::vector<int64_t> one_id(1, nxt);
            std::vector<float> one_emb;
            emb.lookup(one_id, one_emb);
            int64_t shp_dk[4] = {1, HEADS, dec_len, HEAD_DIM};
            int64_t shp_ek[4] = {1, HEADS, S, HEAD_DIM};
            std::vector<Ort::Value> pins;
            pins.reserve(past_in_names.size());
            for (size_t i = 0; i < past_in_names.size(); ++i) {
                const std::string& nm = past_in_names[i];
                if (nm == "encoder_attention_mask") {
                    pins.push_back(Ort::Value::CreateTensor<int64_t>(mem, mask.data(), mask.size(), shp_ids, 2));
                } else if (nm == "input_ids") {
                    pins.push_back(Ort::Value::CreateTensor<int64_t>(mem, one_id.data(), one_id.size(), shp_d1, 2));
                } else if (nm == "inputs_embeds") {
                    pins.push_back(Ort::Value::CreateTensor<float>(mem, one_emb.data(), one_emb.size(), shp_e1, 3));
                } else {
                    int layer = -1; std::string kind;
                    ParsePast(nm, layer, kind);
                    if (layer < 0) throw std::runtime_error("bad past name " + nm);
                    if (kind == "decoder.key")
                        pins.push_back(Ort::Value::CreateTensor<float>(mem, dec_k[layer].data(), dec_k[layer].size(), shp_dk, 4));
                    else if (kind == "decoder.value")
                        pins.push_back(Ort::Value::CreateTensor<float>(mem, dec_v[layer].data(), dec_v[layer].size(), shp_dk, 4));
                    else if (kind == "encoder.key")
                        pins.push_back(Ort::Value::CreateTensor<float>(mem, enc_k[layer].data(), enc_k[layer].size(), shp_ek, 4));
                    else if (kind == "encoder.value")
                        pins.push_back(Ort::Value::CreateTensor<float>(mem, enc_v[layer].data(), enc_v[layer].size(), shp_ek, 4));
                    else
                        throw std::runtime_error("bad past kind " + kind);
                }
            }
            std::vector<Ort::Value> pouts = s_past->Run(
                Ort::RunOptions{nullptr}, past_in_c.data(), pins.data(), pins.size(),
                past_out_c.data(), past_out_c.size());
            nxt = -1;
            for (size_t k = 0; k < past_out_names.size(); ++k) {
                const std::string& nm = past_out_names[k];
                if (nm == "logits") { nxt = ArgmaxLogits(pouts[k]); continue; }
                int layer = -1; std::string kind;
                if (ParsePresent(nm, layer, kind)) {
                    if (kind == "decoder.key") dec_k[layer] = CopyTensorF(pouts[k]);
                    else if (kind == "decoder.value") dec_v[layer] = CopyTensorF(pouts[k]);
                }
            }
            dec_len += 1;
        }
        return out_ids;
    }
};

// ======================= Android 封装：内存加载 + 类接口 =======================

namespace opusmt {

struct OpusMt::Impl {
    Tokenizer tok;
    Embedding emb;
    std::unique_ptr<Runtime> rt;
    bool ready = false;
};

OpusMt::OpusMt() : impl_(new Impl()) {}
OpusMt::~OpusMt() {}

bool OpusMt::Load(opusmt::AssetReader* reader, const std::string& dir) {
    if (!reader) return false;
    impl_->ready = false;

    std::string buf;
    if (!reader->readWhole(dir + "/tokenizer.bin", buf)) return false;
    if (!impl_->tok.loadFromMemory(reinterpret_cast<const uint8_t*>(buf.data()), buf.size())) return false;
    buf.clear(); buf.shrink_to_fit();

    if (!impl_->emb.load(*reader, dir)) return false;

    std::string enc, dec, past;
    if (!reader->readWhole(dir + "/encoder_model_int8.onnx", enc)) return false;
    if (!reader->readWhole(dir + "/decoder_model_int8.onnx", dec)) return false;
    if (!reader->readWhole(dir + "/decoder_with_past_model_int8.onnx", past)) return false;

    try {
        impl_->rt.reset(new Runtime(enc, dec, past));
    } catch (const std::exception& e) {
        printf("[opus_mt] load failed: %s\n", e.what());
        impl_->rt.reset();
        return false;
    }
    impl_->ready = true;
    return true;
}

std::string OpusMt::Translate(const std::string& text, int max_len) {
    if (!impl_->ready || !impl_->rt || text.empty()) return std::string();
    try {
        std::vector<int64_t> oids = impl_->rt->greedy(impl_->tok, impl_->emb, text, max_len);
        return impl_->tok.decode(oids);
    } catch (const std::exception& e) {
        printf("[opus_mt] translate failed: %s\n", e.what());
        return std::string();
    }
}

bool OpusMt::IsReady() const { return impl_->ready; }

std::string OpusMt::Version() {
    return Ort::GetVersionString();
}

}  // namespace opusmt