// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/image.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>

#include "optima/io.h"

namespace optima {

bool decodeJpeg(const uint8_t* data, size_t size, Image& out, std::string* error);  // src/jpeg.cpp
bool decodeExr(const uint8_t* data, size_t size, Image& out, std::string* error);   // src/exr.cpp
bool encodeExr(const Image& image, bool halfFloats, std::vector<uint8_t>& out, std::string* error);

// ---------------------------------------------------------------- Image

Image::Image(uint32_t w, uint32_t h, uint32_t ch, SampleType t)
    : width(w), height(h), channels(ch), type(t) {
    bytes.assign(size_t(w) * h * bytesPerPixel(), 0);
}

size_t Image::bytesPerPixel() const {
    size_t perCh = (type == SampleType::UInt8) ? 1 : (type == SampleType::UInt16 ? 2 : 4);
    return size_t(channels) * perCh;
}

void Image::texelClamped(int x, int y, Real* out) const {
    if (empty() || !out) return;
    x = std::clamp(x, 0, int(width) - 1);
    y = std::clamp(y, 0, int(height) - 1);
    const size_t idx = (size_t(y) * width + size_t(x)) * channels;
    if (type == SampleType::UInt8) {
        const uint8_t* p = bytes.data() + idx;
        for (uint32_t c = 0; c < channels; ++c) out[c] = Real(p[c]) * Real(1.0 / 255.0);
    } else if (type == SampleType::UInt16) {
        const uint16_t* p = reinterpret_cast<const uint16_t*>(bytes.data()) + idx;
        for (uint32_t c = 0; c < channels; ++c) out[c] = Real(p[c]) * Real(1.0 / 65535.0);
    } else {
        const float* p = reinterpret_cast<const float*>(bytes.data()) + idx;
        for (uint32_t c = 0; c < channels; ++c) out[c] = Real(p[c]);
    }
}

void Image::sampleBilinear(Real u, Real v, bool wrap, Real* out) const {
    if (empty() || !out) return;
    if (wrap) {
        u = u - std::floor(u);
        v = v - std::floor(v);
    } else {
        u = std::clamp(u, Real(0), Real(1));
        v = std::clamp(v, Real(0), Real(1));
    }
    const Real fx = u * Real(width) - Real(0.5);
    const Real fy = v * Real(height) - Real(0.5);
    int x0 = static_cast<int>(std::floor(fx));
    int y0 = static_cast<int>(std::floor(fy));
    const Real tx = fx - Real(x0);
    const Real ty = fy - Real(y0);
    int x1 = x0 + 1;
    int y1 = y0 + 1;

    auto mapCoord = [&](int c, uint32_t n) -> int {
        if (wrap) {
            int m = c % int(n);
            return m < 0 ? m + int(n) : m;
        }
        return std::clamp(c, 0, int(n) - 1);
    };
    x0 = mapCoord(x0, width);
    x1 = mapCoord(x1, width);
    y0 = mapCoord(y0, height);
    y1 = mapCoord(y1, height);

    Real s00[4]{}, s10[4]{}, s01[4]{}, s11[4]{};
    const uint32_t ch = std::min<uint32_t>(channels, 4);
    texelClamped(x0, y0, s00);
    texelClamped(x1, y0, s10);
    texelClamped(x0, y1, s01);
    texelClamped(x1, y1, s11);
    for (uint32_t c = 0; c < ch; ++c) {
        Real a = s00[c] * (Real(1) - tx) + s10[c] * tx;
        Real b = s01[c] * (Real(1) - tx) + s11[c] * tx;
        out[c] = a * (Real(1) - ty) + b * ty;
    }
}

void Image::setTexel(int x, int y, const Real* in) {
    if (empty() || !in || x < 0 || y < 0 || x >= int(width) || y >= int(height)) return;
    const size_t idx = (size_t(y) * width + size_t(x)) * channels;
    if (type == SampleType::UInt8) {
        uint8_t* p = bytes.data() + idx;
        for (uint32_t c = 0; c < channels; ++c) {
            Real v = std::clamp(in[c], Real(0), Real(1));
            p[c] = static_cast<uint8_t>(std::lround(v * Real(255)));
        }
    } else if (type == SampleType::UInt16) {
        uint16_t* p = reinterpret_cast<uint16_t*>(bytes.data()) + idx;
        for (uint32_t c = 0; c < channels; ++c) {
            Real v = std::clamp(in[c], Real(0), Real(1));
            p[c] = static_cast<uint16_t>(std::lround(v * Real(65535)));
        }
    } else {
        float* p = reinterpret_cast<float*>(bytes.data()) + idx;
        for (uint32_t c = 0; c < channels; ++c) p[c] = float(in[c]);
    }
}

void Image::convertTo(SampleType target) {
    if (type == target) return;
    Image dst(width, height, channels, target);
    dst.sRGB = (target != SampleType::Float32) && sRGB;
    std::vector<Real> tmp(channels);
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            texelClamped(int(x), int(y), tmp.data());
            dst.setTexel(int(x), int(y), tmp.data());
        }
    }
    *this = std::move(dst);
}

void Image::makeRGBA() {
    if (channels == 4) return;
    Image dst(width, height, 4, type);
    dst.sRGB = sRGB;
    std::vector<Real> src(channels);
    Real out[4];
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            texelClamped(int(x), int(y), src.data());
            if (channels == 1) {
                out[0] = out[1] = out[2] = src[0];
                out[3] = Real(1);
            } else if (channels == 2) {
                out[0] = out[1] = out[2] = src[0];
                out[3] = src[1];
            } else {
                out[0] = src[0];
                out[1] = src[1];
                out[2] = src[2];
                out[3] = Real(1);
            }
            dst.setTexel(int(x), int(y), out);
        }
    }
    *this = std::move(dst);
}

namespace {

Image convertChannels(const Image& src, uint32_t targetCh) {
    if (targetCh == 0 || targetCh == src.channels) return src;
    Image dst(src.width, src.height, targetCh, src.type);
    dst.sRGB = src.sRGB;
    std::vector<Real> in(src.channels);
    Real out[4]{};
    for (uint32_t y = 0; y < src.height; ++y) {
        for (uint32_t x = 0; x < src.width; ++x) {
            src.texelClamped(int(x), int(y), in.data());
            Real r = in[0];
            Real g = src.channels >= 3 ? in[1] : in[0];
            Real b = src.channels >= 3 ? in[2] : in[0];
            Real a = (src.channels == 4) ? in[3] : (src.channels == 2 ? in[1] : Real(1));
            if (targetCh == 1) {
                out[0] = (src.channels >= 3) ? (Real(0.2126) * r + Real(0.7152) * g + Real(0.0722) * b) : r;
            } else if (targetCh == 3) {
                out[0] = r; out[1] = g; out[2] = b;
            } else {
                out[0] = r; out[1] = g; out[2] = b; out[3] = a;
            }
            dst.setTexel(int(x), int(y), out);
        }
    }
    return dst;
}

}  // namespace

// ---------------------------------------------------------------- CRC32 & Adler32

uint32_t crc32(const uint8_t* data, size_t size, uint32_t seed) {
    static const std::array<uint32_t, 256> table = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            t[i] = c;
        }
        return t;
    }();
    uint32_t c = ~seed;
    for (size_t i = 0; i < size; ++i) c = table[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
    return ~c;
}

uint32_t adler32(const uint8_t* data, size_t size, uint32_t seed) {
    constexpr uint32_t kMod = 65521u;
    uint32_t s1 = seed & 0xFFFFu;
    uint32_t s2 = (seed >> 16) & 0xFFFFu;
    for (size_t i = 0; i < size; ++i) {
        s1 = (s1 + data[i]) % kMod;
        s2 = (s2 + s1) % kMod;
    }
    return (s2 << 16) | s1;
}

// ---------------------------------------------------------------- RFC 1951 inflate / deflate

namespace {

struct BitReader {
    const uint8_t* data;
    size_t size;
    size_t bytePos = 0;
    uint32_t bitBuf = 0;
    int bitCount = 0;

    bool readBits(int n, uint32_t& out) {
        while (bitCount < n) {
            if (bytePos >= size) return false;
            bitBuf |= uint32_t(data[bytePos++]) << bitCount;
            bitCount += 8;
        }
        out = bitBuf & ((1u << n) - 1u);
        bitBuf >>= n;
        bitCount -= n;
        return true;
    }

    void alignToByte() {
        int drop = bitCount & 7;
        bitBuf >>= drop;
        bitCount -= drop;
    }

    bool readBytes(uint8_t* dst, size_t n) {
        alignToByte();
        while (bitCount >= 8 && n > 0) {
            *dst++ = uint8_t(bitBuf & 0xFFu);
            bitBuf >>= 8;
            bitCount -= 8;
            --n;
        }
        if (bytePos + n > size) return false;
        if (n > 0) {
            std::memcpy(dst, data + bytePos, n);
            bytePos += n;
        }
        return true;
    }
};

struct HuffmanTree {
    static constexpr int kMaxBits = 15;
    std::array<int, kMaxBits + 1> counts{};
    std::vector<uint16_t> symbols;

    bool build(const uint8_t* lengths, int numSymbols) {
        counts.fill(0);
        int maxLen = 0;
        for (int i = 0; i < numSymbols; ++i) {
            if (lengths[i] > kMaxBits) return false;
            counts[lengths[i]]++;
            if (lengths[i] > maxLen) maxLen = lengths[i];
        }
        if (counts[0] == numSymbols) {
            symbols.clear();
            return true;
        }
        int left = 1;
        for (int len = 1; len <= kMaxBits; ++len) {
            left <<= 1;
            left -= counts[len];
            if (left < 0) return false;
        }
        std::array<int, kMaxBits + 1> offs{};
        offs[1] = 0;
        for (int len = 1; len < kMaxBits; ++len) offs[len + 1] = offs[len] + counts[len];
        symbols.assign(size_t(numSymbols), 0);
        for (int s = 0; s < numSymbols; ++s) {
            if (lengths[s] != 0) symbols[offs[lengths[s]]++] = uint16_t(s);
        }
        return true;
    }

    bool decode(BitReader& br, uint16_t& sym) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            uint32_t bit = 0;
            if (!br.readBits(1, bit)) return false;
            code = (code << 1) | int(bit);
            int count = counts[len];
            if (code - count < first) {
                sym = symbols[size_t(index + (code - first))];
                return true;
            }
            index += count;
            first = (first + count) << 1;
        }
        return false;
    }
};

constexpr uint16_t kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                   31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                   2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t kDistBase[30] = {1,    2,    3,    4,    5,    7,    9,    13,    17,    25,
                                    33,   49,   65,   97,   129,  193,  257,  385,   513,   769,
                                    1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

bool inflateHuffmanBlock(BitReader& br, const HuffmanTree& litLen, const HuffmanTree& dist,
                         std::vector<uint8_t>& out, size_t baseOut, size_t maxOutput) {
    for (;;) {
        if (out.size() - baseOut > maxOutput) return false;
        uint16_t sym = 0;
        if (!litLen.decode(br, sym)) return false;
        if (sym < 256) {
            out.push_back(uint8_t(sym));
        } else if (sym == 256) {
            return true;
        } else {
            if (sym > 285) return false;
            int li = sym - 257;
            uint32_t extra = 0;
            if (kLenExtra[li] > 0 && !br.readBits(kLenExtra[li], extra)) return false;
            size_t len = kLenBase[li] + extra;

            uint16_t dsym = 0;
            if (!dist.decode(br, dsym) || dsym > 29) return false;
            uint32_t dextra = 0;
            if (kDistExtra[dsym] > 0 && !br.readBits(kDistExtra[dsym], dextra)) return false;
            size_t distance = kDistBase[dsym] + dextra;
            if (distance == 0 || distance > out.size() - baseOut) return false;

            for (size_t i = 0; i < len; ++i) {
                out.push_back(out[out.size() - distance]);
            }
        }
    }
}

struct BitWriter {
    std::vector<uint8_t>& out;
    uint32_t bitBuf = 0;
    int bitCount = 0;

    void writeBits(uint32_t bits, int n) {
        bitBuf |= (bits << bitCount);
        bitCount += n;
        while (bitCount >= 8) {
            out.push_back(uint8_t(bitBuf & 0xFFu));
            bitBuf >>= 8;
            bitCount -= 8;
        }
    }

    void writeBitsRev(uint32_t code, int n) {
        uint32_t rev = 0;
        for (int i = 0; i < n; ++i) {
            rev = (rev << 1) | ((code >> i) & 1u);
        }
        writeBits(rev, n);
    }

    void flush() {
        if (bitCount > 0) {
            out.push_back(uint8_t(bitBuf & 0xFFu));
            bitBuf = 0;
            bitCount = 0;
        }
    }
};

inline void writeFixedLit(BitWriter& bw, uint32_t sym) {
    if (sym <= 143) bw.writeBitsRev(0x30u + sym, 8);
    else if (sym <= 255) bw.writeBitsRev(0x190u + (sym - 144), 9);
    else if (sym <= 279) bw.writeBitsRev(sym - 256, 7);
    else bw.writeBitsRev(0xC0u + (sym - 280), 8);
}

void deflateFixedBlock(const uint8_t* data, size_t size, std::vector<uint8_t>& out) {
    BitWriter bw{out};
    bw.writeBits(1, 1);  // BFINAL = 1
    bw.writeBits(1, 2);  // BTYPE = 01 (fixed Huffman)

    // Lightweight LZ77 hash-chain matcher (window 32768, min match 3, max match 258).
    constexpr uint32_t kHashBits = 14;
    constexpr uint32_t kHashSize = 1u << kHashBits;
    constexpr int32_t kNone = -1;
    std::vector<int32_t> head(kHashSize, kNone);
    std::vector<int32_t> prev(size, kNone);

    auto hash3 = [&](size_t p) -> uint32_t {
        uint32_t v = (uint32_t(data[p]) << 16) | (uint32_t(data[p + 1]) << 8) | uint32_t(data[p + 2]);
        return ((v * 2654435761u) >> (32 - kHashBits)) & (kHashSize - 1u);
    };

    size_t pos = 0;
    while (pos < size) {
        size_t bestLen = 0;
        size_t bestDist = 0;
        if (pos + 3 <= size) {
            uint32_t h = hash3(pos);
            int32_t cur = head[h];
            prev[pos] = cur;
            head[h] = static_cast<int32_t>(pos);

            const size_t maxLen = std::min<size_t>(258, size - pos);
            int steps = 0;
            while (cur != kNone && steps < 24) {
                size_t dist = pos - size_t(cur);
                if (dist > 32768) break;
                size_t len = 0;
                while (len < maxLen && data[size_t(cur) + len] == data[pos + len]) ++len;
                if (len >= 3 && len > bestLen) {
                    bestLen = len;
                    bestDist = dist;
                    if (len == maxLen) break;
                }
                cur = prev[size_t(cur)];
                ++steps;
            }
        }

        if (bestLen >= 3) {
            // Find length symbol.
            int li = 28;
            for (int i = 0; i < 28; ++i) {
                if (bestLen < kLenBase[i + 1]) { li = i; break; }
            }
            writeFixedLit(bw, uint32_t(257 + li));
            if (kLenExtra[li] > 0) bw.writeBits(uint32_t(bestLen - kLenBase[li]), kLenExtra[li]);

            // Find distance symbol.
            int di = 29;
            for (int i = 0; i < 29; ++i) {
                if (bestDist < kDistBase[i + 1]) { di = i; break; }
            }
            bw.writeBitsRev(uint32_t(di), 5);
            if (kDistExtra[di] > 0) bw.writeBits(uint32_t(bestDist - kDistBase[di]), kDistExtra[di]);

            // Insert skipped positions into hash table for better compression ratio.
            for (size_t k = 1; k < bestLen && pos + k + 3 <= size; ++k) {
                uint32_t h = hash3(pos + k);
                prev[pos + k] = head[h];
                head[h] = static_cast<int32_t>(pos + k);
            }
            pos += bestLen;
        } else {
            writeFixedLit(bw, data[pos++]);
        }
    }
    writeFixedLit(bw, 256);  // end-of-block
    bw.flush();
}

}  // namespace

bool inflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out, size_t maxOutput) {
    BitReader br{data, size};
    const size_t baseOut = out.size();

    for (;;) {
        uint32_t bfinal = 0, btype = 0;
        if (!br.readBits(1, bfinal) || !br.readBits(2, btype)) return false;

        if (btype == 0) {
            uint8_t hdr[4];
            if (!br.readBytes(hdr, 4)) return false;
            uint16_t len = uint16_t(hdr[0]) | (uint16_t(hdr[1]) << 8);
            uint16_t nlen = uint16_t(hdr[2]) | (uint16_t(hdr[3]) << 8);
            if ((len ^ 0xFFFFu) != nlen) return false;
            size_t oldSize = out.size();
            if (oldSize - baseOut + len > maxOutput) return false;
            out.resize(oldSize + len);
            if (len > 0 && !br.readBytes(out.data() + oldSize, len)) return false;
        } else if (btype == 1) {
            uint8_t litLengths[288];
            for (int i = 0; i <= 143; ++i) litLengths[i] = 8;
            for (int i = 144; i <= 255; ++i) litLengths[i] = 9;
            for (int i = 256; i <= 279; ++i) litLengths[i] = 7;
            for (int i = 280; i <= 287; ++i) litLengths[i] = 8;
            uint8_t distLengths[32];
            for (int i = 0; i < 32; ++i) distLengths[i] = 5;
            HuffmanTree litTree, distTree;
            if (!litTree.build(litLengths, 288) || !distTree.build(distLengths, 32)) return false;
            if (!inflateHuffmanBlock(br, litTree, distTree, out, baseOut, maxOutput)) return false;
        } else if (btype == 2) {
            uint32_t hlit = 0, hdist = 0, hclen = 0;
            if (!br.readBits(5, hlit) || !br.readBits(5, hdist) || !br.readBits(4, hclen)) return false;
            int nLit = int(hlit) + 257;
            int nDist = int(hdist) + 1;
            int nCLen = int(hclen) + 4;
            if (nLit > 286 || nDist > 30) return false;

            static constexpr uint8_t kOrder[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                                   11, 4,  12, 3, 13, 2, 14, 1, 15};
            uint8_t clLengths[19]{};
            for (int i = 0; i < nCLen; ++i) {
                uint32_t v = 0;
                if (!br.readBits(3, v)) return false;
                clLengths[kOrder[i]] = uint8_t(v);
            }
            HuffmanTree clTree;
            if (!clTree.build(clLengths, 19)) return false;

            std::vector<uint8_t> lengths(size_t(nLit + nDist), 0);
            int idx = 0;
            while (idx < nLit + nDist) {
                uint16_t sym = 0;
                if (!clTree.decode(br, sym)) return false;
                if (sym < 16) {
                    lengths[idx++] = uint8_t(sym);
                } else if (sym == 16) {
                    if (idx == 0) return false;
                    uint32_t rep = 0;
                    if (!br.readBits(2, rep)) return false;
                    int cnt = int(rep) + 3;
                    if (idx + cnt > nLit + nDist) return false;
                    uint8_t prevLen = lengths[idx - 1];
                    for (int k = 0; k < cnt; ++k) lengths[idx++] = prevLen;
                } else if (sym == 17) {
                    uint32_t rep = 0;
                    if (!br.readBits(3, rep)) return false;
                    int cnt = int(rep) + 3;
                    if (idx + cnt > nLit + nDist) return false;
                    for (int k = 0; k < cnt; ++k) lengths[idx++] = 0;
                } else if (sym == 18) {
                    uint32_t rep = 0;
                    if (!br.readBits(7, rep)) return false;
                    int cnt = int(rep) + 11;
                    if (idx + cnt > nLit + nDist) return false;
                    for (int k = 0; k < cnt; ++k) lengths[idx++] = 0;
                } else {
                    return false;
                }
            }
            HuffmanTree litTree, distTree;
            if (!litTree.build(lengths.data(), nLit) ||
                !distTree.build(lengths.data() + nLit, nDist)) {
                return false;
            }
            if (!inflateHuffmanBlock(br, litTree, distTree, out, baseOut, maxOutput)) return false;
        } else {
            return false;
        }

        if (bfinal) return out.size() - baseOut <= maxOutput;
    }
}

bool zlibInflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out, size_t maxOutput) {
    if (!data || size < 6) return false;
    uint8_t cmf = data[0], flg = data[1];
    if ((cmf & 0x0Fu) != 8) return false;
    if (((uint16_t(cmf) << 8) | flg) % 31 != 0) return false;
    if (flg & 0x20u) return false;  // preset dictionary not supported
    const size_t baseOut = out.size();
    if (!inflate(data + 2, size - 6, out, maxOutput)) return false;
    uint32_t expected = (uint32_t(data[size - 4]) << 24) | (uint32_t(data[size - 3]) << 16) |
                        (uint32_t(data[size - 2]) << 8) | uint32_t(data[size - 1]);
    uint32_t actual = adler32(out.data() + baseOut, out.size() - baseOut);
    return expected == actual;
}

void zlibDeflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out, bool compress) {
    // zlib header: CMF=0x78 (deflate, 32K window), FLG=0x01 (no dict, FCHECK valid: 0x7801 % 31 == 0)
    out.push_back(0x78);
    out.push_back(0x01);

    if (!compress || size == 0) {
        size_t pos = 0;
        do {
            size_t chunk = std::min<size_t>(65535, size - pos);
            uint8_t finalBit = (pos + chunk == size) ? 1 : 0;
            out.push_back(finalBit);
            uint16_t len = uint16_t(chunk);
            uint16_t nlen = uint16_t(~len);
            out.push_back(uint8_t(len & 0xFFu));
            out.push_back(uint8_t(len >> 8));
            out.push_back(uint8_t(nlen & 0xFFu));
            out.push_back(uint8_t(nlen >> 8));
            if (chunk > 0) out.insert(out.end(), data + pos, data + pos + chunk);
            pos += chunk;
        } while (pos < size);
    } else {
        deflateFixedBlock(data, size, out);
    }

    uint32_t adl = adler32(data, size);
    out.push_back(uint8_t((adl >> 24) & 0xFFu));
    out.push_back(uint8_t((adl >> 16) & 0xFFu));
    out.push_back(uint8_t((adl >> 8) & 0xFFu));
    out.push_back(uint8_t(adl & 0xFFu));
}

// ---------------------------------------------------------------- Format detection

ImageFormat detectImageFormat(const uint8_t* data, size_t size) {
    if (!data || size < 4) return ImageFormat::Unknown;
    static constexpr uint8_t kPngSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (size >= 8 && std::memcmp(data, kPngSig, 8) == 0) return ImageFormat::PNG;
    if (data[0] == 'B' && data[1] == 'M' && size >= 54) return ImageFormat::BMP;
    if (data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) return ImageFormat::JPEG;
    if (data[0] == 0x76 && data[1] == 0x2f && data[2] == 0x31 && data[3] == 0x01) return ImageFormat::EXR;
    if (size >= 18) {
        uint8_t imgType = data[2];
        uint8_t bpp = data[16];
        if ((imgType == 2 || imgType == 3 || imgType == 10 || imgType == 11) &&
            (bpp == 8 || bpp == 16 || bpp == 24 || bpp == 32)) {
            return ImageFormat::TGA;
        }
    }
    return ImageFormat::Unknown;
}

const char* imageFormatName(ImageFormat f) {
    switch (f) {
        case ImageFormat::PNG: return "PNG";
        case ImageFormat::TGA: return "TGA";
        case ImageFormat::BMP: return "BMP";
        case ImageFormat::JPEG: return "JPEG";
        case ImageFormat::EXR: return "EXR";
        default: return "Unknown";
    }
}

// ---------------------------------------------------------------- PNG codec

namespace {

inline uint32_t readBE32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
inline void writeBE32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(uint8_t((v >> 24) & 0xFFu));
    out.push_back(uint8_t((v >> 16) & 0xFFu));
    out.push_back(uint8_t((v >> 8) & 0xFFu));
    out.push_back(uint8_t(v & 0xFFu));
}
inline uint16_t readLE16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
inline uint32_t readLE32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

inline uint8_t paethPredictor(int a, int b, int c) {
    int p = a + b - c;
    int pa = std::abs(p - a);
    int pb = std::abs(p - b);
    int pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) return uint8_t(a);
    if (pb <= pc) return uint8_t(b);
    return uint8_t(c);
}

bool unfilterScanlines(const uint8_t* src, size_t srcSize, uint32_t h, size_t bpp,
                       size_t stride, std::vector<uint8_t>& raw) {
    if (srcSize < size_t(h) * (stride + 1)) return false;
    raw.resize(size_t(h) * stride);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t filter = src[size_t(y) * (stride + 1)];
        const uint8_t* in = src + size_t(y) * (stride + 1) + 1;
        uint8_t* dst = raw.data() + size_t(y) * stride;
        const uint8_t* prev = y > 0 ? (raw.data() + size_t(y - 1) * stride) : nullptr;
        switch (filter) {
            case 0: std::memcpy(dst, in, stride); break;
            case 1:
                for (size_t i = 0; i < stride; ++i) {
                    uint8_t a = i >= bpp ? dst[i - bpp] : 0;
                    dst[i] = uint8_t(in[i] + a);
                }
                break;
            case 2:
                for (size_t i = 0; i < stride; ++i) {
                    uint8_t b = prev ? prev[i] : 0;
                    dst[i] = uint8_t(in[i] + b);
                }
                break;
            case 3:
                for (size_t i = 0; i < stride; ++i) {
                    uint8_t a = i >= bpp ? dst[i - bpp] : 0;
                    uint8_t b = prev ? prev[i] : 0;
                    dst[i] = uint8_t(in[i] + ((int(a) + int(b)) >> 1));
                }
                break;
            case 4:
                for (size_t i = 0; i < stride; ++i) {
                    uint8_t a = i >= bpp ? dst[i - bpp] : 0;
                    uint8_t b = prev ? prev[i] : 0;
                    uint8_t c = (prev && i >= bpp) ? prev[i - bpp] : 0;
                    dst[i] = uint8_t(in[i] + paethPredictor(a, b, c));
                }
                break;
            default: return false;
        }
    }
    return true;
}

bool decodePng(const uint8_t* data, size_t size, Image& out, std::string* error) {
    static constexpr uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (size < 33 || std::memcmp(data, kSig, 8) != 0) {
        if (error) *error = "invalid PNG signature";
        return false;
    }

    uint32_t w = 0, h = 0;
    uint8_t bitDepth = 0, colorType = 0, interlace = 0;
    bool gotIhdr = false;
    std::vector<uint8_t> idat;
    std::vector<uint8_t> palette;
    std::vector<uint8_t> trns;

    size_t pos = 8;
    while (pos + 12 <= size) {
        uint32_t len = readBE32(data + pos);
        const char* type = reinterpret_cast<const char*>(data + pos + 4);
        if (pos + 12 + size_t(len) > size) {
            if (error) *error = "truncated PNG chunk";
            return false;
        }
        const uint8_t* payload = data + pos + 8;
        if (std::memcmp(type, "IHDR", 4) == 0) {
            if (len != 13) return false;
            w = readBE32(payload);
            h = readBE32(payload + 4);
            bitDepth = payload[8];
            colorType = payload[9];
            if (payload[10] != 0 || payload[11] != 0) {
                if (error) *error = "unsupported PNG compression/filter method";
                return false;
            }
            interlace = payload[12];
            gotIhdr = true;
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            palette.assign(payload, payload + len);
        } else if (std::memcmp(type, "tRNS", 4) == 0) {
            trns.assign(payload, payload + len);
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), payload, payload + len);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += 12 + size_t(len);
    }

    if (!gotIhdr || w == 0 || h == 0 || interlace > 1) {
        if (error) *error = "invalid PNG header";
        return false;
    }
    uint32_t srcCh = 0;
    switch (colorType) {
        case 0: srcCh = 1; break;
        case 2: srcCh = 3; break;
        case 3: srcCh = 1; break;
        case 4: srcCh = 2; break;
        case 6: srcCh = 4; break;
        default:
            if (error) *error = "unsupported PNG color type";
            return false;
    }
    const bool depthOk = bitDepth == 8 || (bitDepth == 16 && colorType != 3) ||
                         ((bitDepth == 1 || bitDepth == 2 || bitDepth == 4) && (colorType == 0 || colorType == 3));
    if (!depthOk) {
        if (error) *error = "unsupported PNG bit depth";
        return false;
    }

    // Sizes in double precision because the product of header fields can exceed 64 bits. The upper
    // bound has room for the filter bytes and row padding of all seven interlace passes.
    const double pixelBytes = double(w) * h * srcCh * bitDepth / 8;
    const double maxBytes = pixelBytes + 8.0 * h + 64;
    std::vector<uint8_t> inflated;
    if (!zlibInflate(idat.data(), idat.size(), inflated, maxBytes < 1e15 ? size_t(maxBytes) : SIZE_MAX)) {
        if (error) *error = "PNG zlib inflate failed";
        return false;
    }
    if (pixelBytes > double(inflated.size())) {
        if (error) *error = "PNG has less pixel data than its header announces";
        return false;
    }

    const uint32_t outCh = (colorType == 3) ? (trns.empty() ? 3u : 4u)
                                            : ((colorType == 0 || colorType == 2) && !trns.empty() ? srcCh + 1 : srcCh);
    const Image::SampleType stype = (bitDepth == 16 && colorType != 3) ? Image::SampleType::UInt16
                                                                       : Image::SampleType::UInt8;
    out = Image(w, h, outCh, stype);

    auto writeSampleRow = [&](const uint8_t* rawRow, uint32_t pw, uint32_t y, uint32_t xStart, uint32_t xStep) {
        for (uint32_t px = 0; px < pw; ++px) {
            uint32_t x = xStart + px * xStep;
            if (colorType == 3) {
                uint32_t idx = 0;
                if (bitDepth == 8) idx = rawRow[px];
                else {
                    uint32_t ppb = 8 / bitDepth;
                    uint8_t byte = rawRow[px / ppb];
                    uint32_t shift = (ppb - 1 - (px % ppb)) * bitDepth;
                    idx = (byte >> shift) & ((1u << bitDepth) - 1u);
                }
                uint8_t* dst = out.bytes.data() + (size_t(y) * w + x) * outCh;
                if (idx * 3 + 2 < palette.size()) {
                    dst[0] = palette[idx * 3];
                    dst[1] = palette[idx * 3 + 1];
                    dst[2] = palette[idx * 3 + 2];
                }
                if (outCh == 4) dst[3] = idx < trns.size() ? trns[idx] : 255;
            } else if (bitDepth == 16) {
                uint16_t* dst = reinterpret_cast<uint16_t*>(out.bytes.data()) + (size_t(y) * w + x) * outCh;
                for (uint32_t c = 0; c < srcCh; ++c) {
                    const uint8_t* p = rawRow + (size_t(px) * srcCh + c) * 2;
                    dst[c] = (uint16_t(p[0]) << 8) | uint16_t(p[1]);
                }
                if (outCh > srcCh) {
                    bool match = true;
                    for (uint32_t c = 0; c < srcCh; ++c) {
                        uint16_t tv = (c * 2 + 1 < trns.size())
                                          ? ((uint16_t(trns[c * 2]) << 8) | trns[c * 2 + 1])
                                          : 0;
                        if (dst[c] != tv) match = false;
                    }
                    dst[srcCh] = match ? 0 : 65535;
                }
            } else if (bitDepth == 8) {
                uint8_t* dst = out.bytes.data() + (size_t(y) * w + x) * outCh;
                for (uint32_t c = 0; c < srcCh; ++c) dst[c] = rawRow[size_t(px) * srcCh + c];
                if (outCh > srcCh) {
                    bool match = true;
                    for (uint32_t c = 0; c < srcCh; ++c) {
                        uint8_t tv = (c * 2 + 1 < trns.size()) ? trns[c * 2 + 1] : 0;
                        if (dst[c] != tv) match = false;
                    }
                    dst[srcCh] = match ? 0 : 255;
                }
            } else {
                // 1, 2, 4-bit grayscale
                uint32_t ppb = 8 / bitDepth;
                uint8_t byte = rawRow[px / ppb];
                uint32_t shift = (ppb - 1 - (px % ppb)) * bitDepth;
                uint32_t maxv = (1u << bitDepth) - 1u;
                uint32_t val = (byte >> shift) & maxv;
                uint8_t* dst = out.bytes.data() + (size_t(y) * w + x) * outCh;
                dst[0] = uint8_t((val * 255u) / maxv);
                if (outCh == 2) {
                    uint32_t tv = trns.size() >= 2 ? trns[1] : 0xFFFFu;
                    dst[1] = (val == tv) ? 0 : 255;
                }
            }
        }
    };

    const size_t filterBpp = std::max<size_t>(1, (size_t(srcCh) * bitDepth + 7) / 8);
    if (interlace == 0) {
        size_t stride = (size_t(w) * srcCh * bitDepth + 7) / 8;
        std::vector<uint8_t> raw;
        if (!unfilterScanlines(inflated.data(), inflated.size(), h, filterBpp, stride, raw)) {
            if (error) *error = "PNG scanline unfilter failed";
            return false;
        }
        for (uint32_t y = 0; y < h; ++y) writeSampleRow(raw.data() + size_t(y) * stride, w, y, 0, 1);
    } else {
        static constexpr uint32_t x0[7] = {0, 4, 0, 2, 0, 1, 0};
        static constexpr uint32_t y0[7] = {0, 0, 4, 0, 2, 0, 1};
        static constexpr uint32_t xs[7] = {8, 8, 4, 4, 2, 2, 1};
        static constexpr uint32_t ys[7] = {8, 8, 8, 4, 4, 2, 2};
        size_t off = 0;
        for (int p = 0; p < 7; ++p) {
            if (w <= x0[p] || h <= y0[p]) continue;
            uint32_t pw = (w - x0[p] + xs[p] - 1) / xs[p];
            uint32_t ph = (h - y0[p] + ys[p] - 1) / ys[p];
            size_t stride = (size_t(pw) * srcCh * bitDepth + 7) / 8;
            size_t passBytes = size_t(ph) * (stride + 1);
            if (off + passBytes > inflated.size()) return false;
            std::vector<uint8_t> raw;
            if (!unfilterScanlines(inflated.data() + off, passBytes, ph, filterBpp, stride, raw)) return false;
            for (uint32_t py = 0; py < ph; ++py) {
                writeSampleRow(raw.data() + size_t(py) * stride, pw, y0[p] + py * ys[p], x0[p], xs[p]);
            }
            off += passBytes;
        }
    }
    return true;
}

bool encodePng(const Image& img, bool compress, std::vector<uint8_t>& out, std::string* error) {
    if (img.empty()) {
        if (error) *error = "cannot save empty PNG";
        return false;
    }
    Image work = img;
    if (work.type == Image::SampleType::Float32) work.convertTo(Image::SampleType::UInt8);
    if (work.channels != 1 && work.channels != 2 && work.channels != 3 && work.channels != 4) {
        work.makeRGBA();
    }

    uint8_t colorType = (work.channels == 1) ? 0 : (work.channels == 2 ? 4 : (work.channels == 3 ? 2 : 6));
    uint8_t bitDepth = (work.type == Image::SampleType::UInt16) ? 16 : 8;
    const size_t bpp = work.bytesPerPixel();
    const size_t stride = work.rowBytes();

    std::vector<uint8_t> raw;
    raw.reserve(size_t(work.height) * (stride + 1));
    std::vector<uint8_t> rowBuf(stride);
    for (uint32_t y = 0; y < work.height; ++y) {
        if (bitDepth == 8) {
            std::memcpy(rowBuf.data(), work.bytes.data() + size_t(y) * stride, stride);
        } else {
            const uint16_t* sp = reinterpret_cast<const uint16_t*>(work.bytes.data()) +
                                 size_t(y) * work.width * work.channels;
            for (size_t i = 0; i < size_t(work.width) * work.channels; ++i) {
                rowBuf[i * 2] = uint8_t(sp[i] >> 8);
                rowBuf[i * 2 + 1] = uint8_t(sp[i] & 0xFFu);
            }
        }
        // Sub filter (type 1) is fast and substantially improves deflate ratio on smooth images.
        raw.push_back(1);
        for (size_t i = 0; i < stride; ++i) {
            uint8_t a = i >= bpp ? rowBuf[i - bpp] : 0;
            raw.push_back(uint8_t(rowBuf[i] - a));
        }
    }

    std::vector<uint8_t> zbuf;
    zlibDeflate(raw.data(), raw.size(), zbuf, compress);

    static constexpr uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    out.insert(out.end(), kSig, kSig + 8);

    auto appendChunk = [&](const char tag[4], const uint8_t* payload, size_t len) {
        writeBE32(out, uint32_t(len));
        size_t tagPos = out.size();
        out.insert(out.end(), tag, tag + 4);
        if (len > 0) out.insert(out.end(), payload, payload + len);
        uint32_t c = crc32(out.data() + tagPos, 4 + len);
        writeBE32(out, c);
    };

    uint8_t ihdr[13];
    ihdr[0] = uint8_t(work.width >> 24); ihdr[1] = uint8_t(work.width >> 16);
    ihdr[2] = uint8_t(work.width >> 8);  ihdr[3] = uint8_t(work.width);
    ihdr[4] = uint8_t(work.height >> 24); ihdr[5] = uint8_t(work.height >> 16);
    ihdr[6] = uint8_t(work.height >> 8);  ihdr[7] = uint8_t(work.height);
    ihdr[8] = bitDepth;
    ihdr[9] = colorType;
    ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    appendChunk("IHDR", ihdr, 13);
    appendChunk("IDAT", zbuf.data(), zbuf.size());
    appendChunk("IEND", nullptr, 0);
    return true;
}

// ---------------------------------------------------------------- TGA codec

bool decodeTga(const uint8_t* data, size_t size, Image& out, std::string* error) {
    if (size < 18) {
        if (error) *error = "truncated TGA header";
        return false;
    }
    uint8_t idLen = data[0];
    uint8_t cmapType = data[1];
    uint8_t imgType = data[2];
    uint16_t cmapLen = readLE16(data + 5);
    uint8_t cmapBpp = data[7];
    uint16_t w = readLE16(data + 12);
    uint16_t h = readLE16(data + 14);
    uint8_t bpp = data[16];
    uint8_t desc = data[17];

    if (cmapType != 0 || w == 0 || h == 0 ||
        !(imgType == 2 || imgType == 3 || imgType == 10 || imgType == 11)) {
        if (error) *error = "unsupported TGA variant";
        return false;
    }
    uint32_t ch = (bpp == 8) ? 1 : (bpp == 24 ? 3 : (bpp == 32 ? 4 : 0));
    if (ch == 0) {
        if (error) *error = "unsupported TGA bit depth";
        return false;
    }
    size_t pos = 18 + size_t(idLen) + (cmapType ? size_t(cmapLen) * ((cmapBpp + 7) / 8) : 0);
    if (pos > size) return false;

    const bool rle = (imgType == 10 || imgType == 11);
    const bool topOrigin = (desc & 0x20u) != 0;
    const size_t totalPixels = size_t(w) * h;
    // A run-length packet covers at most 128 pixels, so a short file cannot hold a large image.
    if (totalPixels > (size - pos) * (rle ? 128 : 1)) {
        if (error) *error = "TGA has less pixel data than its header announces";
        return false;
    }
    std::vector<uint8_t> pixels(totalPixels * ch);

    if (!rle) {
        if (pos + pixels.size() > size) return false;
        std::memcpy(pixels.data(), data + pos, pixels.size());
    } else {
        size_t written = 0;
        while (written < totalPixels) {
            if (pos >= size) return false;
            uint8_t hdr = data[pos++];
            size_t count = size_t(hdr & 0x7Fu) + 1;
            if (written + count > totalPixels) return false;
            if (hdr & 0x80u) {
                if (pos + ch > size) return false;
                for (size_t i = 0; i < count; ++i) {
                    std::memcpy(pixels.data() + (written + i) * ch, data + pos, ch);
                }
                pos += ch;
            } else {
                if (pos + count * ch > size) return false;
                std::memcpy(pixels.data() + written * ch, data + pos, count * ch);
                pos += count * ch;
            }
            written += count;
        }
    }

    out = Image(w, h, ch, Image::SampleType::UInt8);
    for (uint32_t y = 0; y < h; ++y) {
        uint32_t sy = topOrigin ? y : (h - 1 - y);
        for (uint32_t x = 0; x < w; ++x) {
            const uint8_t* sp = pixels.data() + (size_t(sy) * w + x) * ch;
            uint8_t* dp = out.bytes.data() + (size_t(y) * w + x) * ch;
            if (ch == 1) {
                dp[0] = sp[0];
            } else {
                dp[0] = sp[2];  // BGR(A) -> RGB(A)
                dp[1] = sp[1];
                dp[2] = sp[0];
                if (ch == 4) dp[3] = sp[3];
            }
        }
    }
    return true;
}

bool encodeTga(const Image& img, std::vector<uint8_t>& out, std::string* error) {
    if (img.empty() || img.width > 65535 || img.height > 65535) {
        if (error) *error = "invalid image dimensions for TGA";
        return false;
    }
    Image work = img;
    if (work.type != Image::SampleType::UInt8) work.convertTo(Image::SampleType::UInt8);
    if (work.channels != 1 && work.channels != 3 && work.channels != 4) work.makeRGBA();

    uint8_t hdr[18]{};
    hdr[2] = (work.channels == 1) ? 3 : 2;
    hdr[12] = uint8_t(work.width & 0xFFu);
    hdr[13] = uint8_t(work.width >> 8);
    hdr[14] = uint8_t(work.height & 0xFFu);
    hdr[15] = uint8_t(work.height >> 8);
    hdr[16] = uint8_t(work.channels * 8);
    hdr[17] = 0x20u | (work.channels == 4 ? 8u : 0u);  // top-left origin
    out.insert(out.end(), hdr, hdr + 18);

    const size_t n = size_t(work.width) * work.height;
    out.reserve(out.size() + n * work.channels);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* sp = work.bytes.data() + i * work.channels;
        if (work.channels == 1) {
            out.push_back(sp[0]);
        } else {
            out.push_back(sp[2]);
            out.push_back(sp[1]);
            out.push_back(sp[0]);
            if (work.channels == 4) out.push_back(sp[3]);
        }
    }
    return true;
}

// ---------------------------------------------------------------- BMP codec

bool decodeBmp(const uint8_t* data, size_t size, Image& out, std::string* error) {
    if (size < 54 || data[0] != 'B' || data[1] != 'M') {
        if (error) *error = "invalid BMP header";
        return false;
    }
    uint32_t pixelOffset = readLE32(data + 10);
    uint32_t dibSize = readLE32(data + 14);
    if (dibSize < 40 || pixelOffset > size) return false;
    int32_t sw = static_cast<int32_t>(readLE32(data + 18));
    int32_t sh = static_cast<int32_t>(readLE32(data + 22));
    uint16_t bpp = readLE16(data + 28);
    uint32_t comp = readLE32(data + 30);
    if (sw <= 0 || sh == 0 || (bpp != 24 && bpp != 32) || (comp != 0 && comp != 3)) {
        if (error) *error = "unsupported BMP format (need uncompressed 24/32-bit)";
        return false;
    }
    const uint32_t w = static_cast<uint32_t>(sw);
    const uint32_t h = sh < 0 ? 0u - static_cast<uint32_t>(sh) : static_cast<uint32_t>(sh);
    const bool topDown = (sh < 0);
    const uint32_t ch = bpp / 8;
    const size_t rowStride = ((size_t(w) * ch) + 3u) & ~size_t(3u);
    if (pixelOffset + rowStride * h > size) return false;

    out = Image(w, h, ch, Image::SampleType::UInt8);
    for (uint32_t y = 0; y < h; ++y) {
        uint32_t sy = topDown ? y : (h - 1 - y);
        const uint8_t* row = data + pixelOffset + size_t(sy) * rowStride;
        for (uint32_t x = 0; x < w; ++x) {
            const uint8_t* sp = row + size_t(x) * ch;
            uint8_t* dp = out.bytes.data() + (size_t(y) * w + x) * ch;
            dp[0] = sp[2];
            dp[1] = sp[1];
            dp[2] = sp[0];
            if (ch == 4) dp[3] = sp[3];
        }
    }
    return true;
}

bool encodeBmp(const Image& img, std::vector<uint8_t>& out, std::string* error) {
    if (img.empty()) {
        if (error) *error = "cannot save empty BMP";
        return false;
    }
    Image work = img;
    if (work.type != Image::SampleType::UInt8) work.convertTo(Image::SampleType::UInt8);
    if (work.channels != 3 && work.channels != 4) work = convertChannels(work, 4);

    const uint32_t ch = work.channels;
    const size_t rowStride = ((size_t(work.width) * ch) + 3u) & ~size_t(3u);
    const uint32_t imgBytes = static_cast<uint32_t>(rowStride * work.height);
    const uint32_t fileSize = 54 + imgBytes;

    auto put16 = [&](uint16_t v) { out.push_back(uint8_t(v)); out.push_back(uint8_t(v >> 8)); };
    auto put32 = [&](uint32_t v) {
        out.push_back(uint8_t(v)); out.push_back(uint8_t(v >> 8));
        out.push_back(uint8_t(v >> 16)); out.push_back(uint8_t(v >> 24));
    };

    out.push_back('B'); out.push_back('M');
    put32(fileSize); put16(0); put16(0); put32(54);
    put32(40);
    put32(work.width);
    put32(work.height);  // bottom-up
    put16(1);
    put16(uint16_t(ch * 8));
    put32(0);
    put32(imgBytes);
    put32(2835); put32(2835); put32(0); put32(0);

    const size_t pad = rowStride - size_t(work.width) * ch;
    for (uint32_t y = work.height; y-- > 0;) {
        for (uint32_t x = 0; x < work.width; ++x) {
            const uint8_t* sp = work.bytes.data() + (size_t(y) * work.width + x) * ch;
            out.push_back(sp[2]);
            out.push_back(sp[1]);
            out.push_back(sp[0]);
            if (ch == 4) out.push_back(sp[3]);
        }
        for (size_t p = 0; p < pad; ++p) out.push_back(0);
    }
    return true;
}

}  // namespace

// ---------------------------------------------------------------- Public load / save

bool loadImage(const uint8_t* data, size_t size, Image& out, const ImageLoadOptions& options, std::string* error) {
    ImageFormat fmt = detectImageFormat(data, size);
    if (error) error->clear();
    bool ok = false;
    switch (fmt) {
        case ImageFormat::PNG: ok = decodePng(data, size, out, error); break;
        case ImageFormat::TGA: ok = decodeTga(data, size, out, error); break;
        case ImageFormat::BMP: ok = decodeBmp(data, size, out, error); break;
        case ImageFormat::JPEG: ok = decodeJpeg(data, size, out, error); break;
        case ImageFormat::EXR: ok = decodeExr(data, size, out, error); break;
        default:
            if (error) *error = "unknown image format";
            return false;
    }
    if (!ok) {
        if (error && error->empty()) *error = std::string("malformed ") + imageFormatName(fmt) + " data";
        return false;
    }
    if (options.forceChannels != 0 && options.forceChannels != out.channels) {
        out = convertChannels(out, options.forceChannels);
    }
    return true;
}

bool loadImageFile(const std::string& path, Image& out, const ImageLoadOptions& options, std::string* error) {
    std::vector<uint8_t> bytes;
    std::string err;
    if (!readFile(path, bytes, err)) {
        if (error) *error = err;
        return false;
    }
    return loadImage(bytes.data(), bytes.size(), out, options, error);
}

bool saveImage(const Image& image, ImageFormat format, const ImageSaveOptions& options, std::vector<uint8_t>& out,
               std::string* error) {
    out.clear();
    Image work = options.forceChannels ? convertChannels(image, options.forceChannels) : image;
    switch (format) {
        case ImageFormat::PNG: return encodePng(work, options.compress, out, error);
        case ImageFormat::TGA: return encodeTga(work, out, error);
        case ImageFormat::BMP: return encodeBmp(work, out, error);
        case ImageFormat::EXR: return encodeExr(work, options.halfFloats, out, error);
        default:
            if (error) *error = "unsupported image save format";
            return false;
    }
}

bool saveImageFile(const std::string& path, const Image& image, const ImageSaveOptions& options, std::string* error) {
    ImageFormat fmt = options.format;
    auto endsWithCI = [&](const char* ext) {
        size_t n = std::strlen(ext);
        if (path.size() < n) return false;
        for (size_t i = 0; i < n; ++i) {
            char a = char(std::tolower(static_cast<unsigned char>(path[path.size() - n + i])));
            if (a != ext[i]) return false;
        }
        return true;
    };
    if (endsWithCI(".tga")) fmt = ImageFormat::TGA;
    else if (endsWithCI(".bmp")) fmt = ImageFormat::BMP;
    else if (endsWithCI(".png")) fmt = ImageFormat::PNG;
    else if (endsWithCI(".exr")) fmt = ImageFormat::EXR;

    std::vector<uint8_t> buf;
    if (!saveImage(image, fmt, options, buf, error)) return false;
    std::string err;
    if (!writeFile(path, buf.data(), buf.size(), err)) {
        if (error) *error = err;
        return false;
    }
    return true;
}

}  // namespace optima
