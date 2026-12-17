// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
//
// Reads JPEG (ITU T.81): baseline, extended and progressive, Huffman coded, 8 bits, grey or three channels. In whole
// numbers only, so that the pixels are the same everywhere; they are those of the reference decoder with its accurate
// transform.
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "optima/image.h"

namespace optima {

bool decodeJpeg(const uint8_t* data, size_t size, Image& out, std::string* error);

namespace {

constexpr uint8_t kZigzag[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
                                 41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
                                 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

struct Huffman {
    bool defined = false;
    std::array<uint16_t, 512> quick{};  ///< for the next 9 bits: length << 8 | symbol, or 0 for longer codes
    std::array<int32_t, 18> end{};      ///< one more than the last code of each length, filled up to 16 bits
    std::array<int32_t, 17> offset{};   ///< from a code to the place of its symbol
    std::vector<uint8_t> symbols;

    bool build(const uint8_t* counts, const uint8_t* from) {
        int code = 0, at = 0;
        quick.fill(0);
        for (int length = 1; length <= 16; ++length) {
            offset[size_t(length)] = at - code;
            for (int i = 0; i < counts[length - 1]; ++i, ++code, ++at) {
                if (length > 9) continue;
                const int first = code << (9 - length), count = 1 << (9 - length);
                if (first + count > 512) return false;
                std::fill_n(quick.begin() + first, count, uint16_t(length << 8 | from[at]));
            }
            if (code > 1 << length) return false;  // more codes than there can be
            end[size_t(length)] = code << (16 - length);
            code <<= 1;
        }
        end[17] = INT32_MAX;
        symbols.assign(from, from + at);
        return defined = true;
    }
};

/// The bits of one scan. At a marker or at the end of the file zeros follow; `overrun` tells if any were used.
class Bits {
public:
    Bits(const uint8_t* data, size_t size, size_t at) : data_(data), size_(size), at_(at) {}

    uint32_t peek(int count) {
        while (held_ < count) {
            uint32_t byte = 0;
            if (at_ < size_ && data_[at_] != 0xFF) {
                byte = data_[at_++];
            } else if (at_ + 1 < size_ && data_[at_ + 1] == 0) {
                byte = 0xFF;
                at_ += 2;
            } else {
                padding_ += 8;
            }
            bits_ = bits_ << 8 | byte;
            held_ += 8;
        }
        return uint32_t(bits_ >> (held_ - count)) & ((1u << count) - 1);
    }
    void skip(int count) { held_ -= count; }
    uint32_t take(int count) {
        if (count == 0) return 0;
        const uint32_t v = peek(count);
        skip(count);
        return v;
    }
    /// A number of `count` bits whose first bit is its sign.
    int number(int count) {
        const int v = int(take(count));
        return count > 0 && v < 1 << (count - 1) ? v - (1 << count) + 1 : v;
    }
    int symbol(const Huffman& h) {
        const uint32_t next = peek(16);
        if (const uint16_t entry = h.quick[next >> 7]) {
            skip(entry >> 8);
            return entry & 0xFF;
        }
        int length = 10;
        while (int32_t(next) >= h.end[size_t(length)]) ++length;
        if (length > 16) return -1;
        skip(length);
        return h.symbols[size_t(int(next >> (16 - length)) + h.offset[size_t(length)])];
    }
    bool overrun() const { return padding_ > held_; }
    /// Goes on behind the next restart marker, which has to be the one expected.
    bool restart(int number) {
        bits_ = 0;
        held_ = padding_ = 0;
        while (at_ + 1 < size_ && data_[at_] == 0xFF && data_[at_ + 1] == 0xFF) ++at_;
        if (at_ + 1 >= size_ || data_[at_] != 0xFF || data_[at_ + 1] != 0xD0 + number % 8) return false;
        at_ += 2;
        return true;
    }
    size_t position() const { return at_; }

private:
    const uint8_t* data_;
    size_t size_, at_;
    uint64_t bits_ = 0;
    int held_ = 0, padding_ = 0;
};

struct Component {
    int id = 0, h = 1, v = 1, quantisation = 0;
    int width = 0, height = 0;     ///< in samples
    int across = 0, down = 0;      ///< blocks, to full units
    std::vector<int16_t> coefficients;
    std::vector<uint8_t> samples;  ///< 8 * across wide
    std::array<uint16_t, 64> steps{};  ///< its quantisation, as it was at its first scan
    const Huffman *dc = nullptr, *ac = nullptr;
    int last = 0;                  ///< DC value of the block before
    bool read = false;             ///< has been in a scan
};

/// Inverse cosine transform after Loeffler, Ligtenberg and Moschytz, with 13 binary digits.
void transform(const int16_t* from, const std::array<uint16_t, 64>& quantisation, uint8_t* to, size_t stride) {
    int64_t work[64];
    // In columns first, then in rows; `shift` drops the digits that are no longer needed.
    auto pass = [](const int64_t (&in)[8], int shift, auto&& put) {
        const int64_t half = int64_t(1) << (shift - 1);
        const int64_t z = (in[2] + in[6]) * 4433, low = z - in[6] * 15137, high = z + in[2] * 6270;
        const int64_t sum = (in[0] + in[4]) * 8192, difference = (in[0] - in[4]) * 8192;
        const int64_t even[4] = {sum + high, difference + low, difference - low, sum - high};
        const int64_t a = in[7] + in[3], b = in[5] + in[1], c = (a + b) * 9633;
        const int64_t p = c - a * 16069, q = c - b * 3196, r = (in[7] + in[1]) * -7373, s = (in[5] + in[3]) * -20995;
        const int64_t odd[4] = {in[1] * 12299 + r + q, in[3] * 25172 + s + p, in[5] * 16819 + s + q, in[7] * 2446 + r + p};
        for (int k = 0; k < 4; ++k) {
            put(k, (even[k] + odd[k] + half) >> shift);
            put(7 - k, (even[k] - odd[k] + half) >> shift);
        }
    };
    for (int x = 0; x < 8; ++x) {
        int64_t in[8];
        for (int y = 0; y < 8; ++y) in[y] = int64_t(from[y * 8 + x]) * quantisation[size_t(y * 8 + x)];
        pass(in, 11, [&](int y, int64_t v) { work[y * 8 + x] = v; });
    }
    for (int y = 0; y < 8; ++y) {
        int64_t in[8];
        std::copy_n(work + y * 8, 8, in);
        pass(in, 18, [&](int x, int64_t v) { to[size_t(y) * stride + size_t(x)] = uint8_t(std::clamp<int64_t>(v + 128, 0, 255)); });
    }
}

class Decoder {
public:
    Decoder(const uint8_t* data, size_t size) : data_(data), size_(size) {}
    std::string error;

    bool decode(Image& out) {
        size_t at = 2;
        bool ended = false;
        for (;;) {
            while (at < size_ && data_[at] != 0xFF) ++at;  // what some programs leave between segments
            while (at < size_ && data_[at] == 0xFF) ++at;
            if (at >= size_) break;
            const uint8_t marker = data_[at++];
            if (marker == 0xD9) {
                ended = true;
                break;
            }
            if (marker == 0 || marker == 1 || (marker >= 0xD0 && marker <= 0xD8)) continue;
            if (at + 2 > size_) return fail("it ends too soon");
            const size_t length = size_t(data_[at]) << 8 | data_[at + 1];
            if (length < 2 || at + length > size_) return fail("it ends too soon");
            const uint8_t* segment = data_ + at + 2;
            const size_t bytes = length - 2;
            at += length;
            if (marker == 0xDB) {
                if (!readQuantisation(segment, bytes)) return fail("bad quantisation table");
            } else if (marker == 0xC4) {
                if (!readHuffman(segment, bytes)) return fail("bad Huffman table");
            } else if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2) {
                if (!readFrame(segment, bytes, marker == 0xC2)) return false;
            } else if (marker >= 0xC3 && marker <= 0xCF && marker != 0xC8 && marker != 0xCC) {
                return fail("lossless and arithmetic coded JPEG files are not supported");
            } else if (marker == 0xDD) {
                if (bytes < 2) return fail("bad restart interval");
                restartInterval_ = segment[0] << 8 | segment[1];
            } else if (marker == 0xEE && bytes >= 12 && std::equal(segment, segment + 5, "Adobe")) {
                adobe_ = segment[11] != 0;
            } else if (marker == 0xE0 && bytes >= 14 && std::equal(segment, segment + 5, "JFIF")) {
                jfif_ = true;
            } else if (marker == 0xDA) {
                if (!readScan(segment, bytes, at)) return false;
            }
        }
        if (components_.empty()) return fail("it has no image");
        // Without an end marker, a progressive file may lack what would make it sharp.
        if (progressive_ && !ended) return fail("it ends too soon");
        for (const Component& c : components_) if (!c.read) return fail("it ends too soon");
        for (Component& c : components_) {
            c.samples.resize(size_t(c.across) * 8 * size_t(c.down) * 8);
            for (int y = 0; y < c.down; ++y) {
                for (int x = 0; x < c.across; ++x) {
                    transform(block(c, x, y), c.steps, &c.samples[(size_t(y) * 8 * size_t(c.across) + size_t(x)) * 8], size_t(c.across) * 8);
                }
            }
            c.coefficients = {};
        }
        write(out);
        return true;
    }

private:
    bool fail(const char* why) {
        error = std::string("cannot read JPEG: ") + why;
        return false;
    }
    static int16_t* block(Component& c, int x, int y) { return &c.coefficients[(size_t(y) * size_t(c.across) + size_t(x)) * 64]; }

    bool readQuantisation(const uint8_t* p, size_t bytes) {
        while (bytes > 0) {
            const bool wide = *p >> 4;
            const size_t id = *p & 15, need = wide ? 129 : 65;
            if (id > 3 || *p >> 4 > 1 || bytes < need) return false;
            for (size_t i = 0; i < 64; ++i) quantisation_[id][kZigzag[i]] = wide ? uint16_t(p[1 + 2 * i] << 8 | p[2 + 2 * i]) : p[1 + i];
            p += need;
            bytes -= need;
        }
        return true;
    }

    bool readHuffman(const uint8_t* p, size_t bytes) {
        while (bytes > 0) {
            if (bytes < 17 || *p >> 4 > 1 || (*p & 15) > 3) return false;
            size_t count = 0;
            for (size_t i = 1; i <= 16; ++i) count += p[i];
            if (count > 256 || bytes < 17 + count || !huffman_[size_t(*p >> 4)][size_t(*p & 15)].build(p + 1, p + 17)) return false;
            p += 17 + count;
            bytes -= 17 + count;
        }
        return true;
    }

    bool readFrame(const uint8_t* p, size_t bytes, bool progressive) {
        if (!components_.empty()) return fail("it has several frames");
        if (bytes < 6 || bytes < 6 + size_t(p[5]) * 3) return fail("bad frame");
        if (p[0] != 8) return fail("only 8 bits per channel are supported");
        height_ = p[1] << 8 | p[2];
        width_ = p[3] << 8 | p[4];
        if (width_ == 0 || height_ == 0) return fail("it has no size");
        if (p[5] != 1 && p[5] != 3) return fail("only grey and RGB are supported, not CMYK");
        progressive_ = progressive;
        std::vector<Component> components(p[5]);
        for (size_t i = 0; i < components.size(); ++i) {
            Component& c = components[i];
            c.id = p[6 + i * 3];
            c.h = p[7 + i * 3] >> 4;
            c.v = p[7 + i * 3] & 15;
            c.quantisation = p[8 + i * 3];
            if (c.h < 1 || c.h > 4 || c.v < 1 || c.v > 4 || c.quantisation > 3) return fail("bad frame");
            if (components.size() == 1) c.h = c.v = 1;
            most_[0] = std::max(most_[0], c.h);
            most_[1] = std::max(most_[1], c.v);
        }
        for (const Component& c : components) if (most_[0] % c.h != 0 || most_[1] % c.v != 0) return fail("this subsampling is not supported");
        units_[0] = (width_ + 8 * most_[0] - 1) / (8 * most_[0]);
        units_[1] = (height_ + 8 * most_[1] - 1) / (8 * most_[1]);
        size_t blocks = 0;
        for (Component& c : components) {
            c.width = (width_ * c.h + most_[0] - 1) / most_[0];
            c.height = (height_ * c.v + most_[1] - 1) / most_[1];
            c.across = units_[0] * c.h;
            c.down = units_[1] * c.v;
            blocks += size_t(c.across) * size_t(c.down);
        }
        // A block takes at least two bits, or one in a progressive file. Without this, a few bytes could ask for gigabytes.
        if (blocks / (progressive ? 8 : 4) > size_) return fail("it has too little data for its size");
        for (Component& c : components) c.coefficients.assign(size_t(c.across) * size_t(c.down) * 64, 0);
        components_ = std::move(components);
        return true;
    }

    bool readScan(const uint8_t* p, size_t bytes, size_t& at) {
        if (components_.empty()) return fail("it has no frame");
        const size_t count = bytes > 0 ? p[0] : 0;
        if (count < 1 || count > components_.size() || bytes < 4 + count * 2) return fail("bad scan");
        if (++scans_ > 100) return fail("it has too many scans");  // real ones have about ten; each can ask for the whole image
        std::vector<Component*> in;
        for (size_t i = 0; i < count; ++i) {
            for (Component& c : components_) {
                if (c.id != p[1 + i * 2] || std::find(in.begin(), in.end(), &c) != in.end()) continue;
                const size_t dc = p[2 + i * 2] >> 4, ac = p[2 + i * 2] & 15;
                if (dc > 3 || ac > 3) return fail("bad scan");
                c.dc = &huffman_[0][dc];
                c.ac = &huffman_[1][ac];
                in.push_back(&c);
                break;
            }
            if (in.size() != i + 1) return fail("bad scan");
        }
        const uint8_t* rest = p + 1 + count * 2;
        first_ = progressive_ ? rest[0] : 0;
        last_ = progressive_ ? rest[1] : 63;
        const int before = progressive_ ? rest[2] >> 4 : 0;
        low_ = progressive_ ? rest[2] & 15 : 0;
        if (first_ > last_ || last_ > 63 || low_ > 13 || (first_ == 0 && last_ != 0 && progressive_) || (first_ > 0 && count != 1)) return fail("bad scan");
        refine_ = before != 0;
        for (Component* c : in) {
            if (!c->read) c->steps = quantisation_[size_t(c->quantisation)];  // a later scan may bring other tables
            if (c->steps[0] == 0) return fail("a quantisation table is missing");
            if ((first_ == 0 && !refine_ && !c->dc->defined) || (last_ > 0 && !c->ac->defined)) return fail("a Huffman table is missing");
        }

        // One component goes block by block over what the image covers, several go unit by unit.
        const bool alone = count == 1;
        const int across = alone ? (in[0]->width + 7) / 8 : units_[0], down = alone ? (in[0]->height + 7) / 8 : units_[1];
        Bits bits(data_, size_, at);
        auto begin = [&] {
            endOfBand_ = 0;
            for (Component* c : in) c->last = 0;
        };
        begin();
        int left = restartInterval_, restarts = 0;
        for (int y = 0; y < down; ++y) {
            for (int x = 0; x < across; ++x) {
                if (restartInterval_ > 0 && left-- == 0) {
                    if (bits.overrun() || !bits.restart(restarts++)) return fail("it is damaged");
                    begin();
                    left = restartInterval_ - 1;
                }
                for (Component* c : in) {
                    for (int v = 0; v < (alone ? 1 : c->v); ++v) {
                        for (int h = 0; h < (alone ? 1 : c->h); ++h) {
                            if (!readBlock(bits, *c, alone ? block(*c, x, y) : block(*c, x * c->h + h, y * c->v + v))) return fail("it is damaged");
                        }
                    }
                }
            }
            if (bits.overrun()) return fail("it ends too soon");
        }
        for (Component* c : in) c->read = true;
        at = bits.position();
        return true;
    }

    bool readBlock(Bits& bits, Component& c, int16_t* to) {
        int k = first_;
        if (k == 0) {
            if (refine_) {
                if (bits.take(1)) to[0] = int16_t(to[0] | 1 << low_);
            } else {
                const int length = bits.symbol(*c.dc);
                if (length < 0 || length > 15) return false;
                c.last = int16_t(c.last + bits.number(length));
                to[0] = int16_t(c.last * (1 << low_));
            }
            k = 1;
        }
        if (last_ == 0) return true;
        if (refine_) return refineBand(bits, *c.ac, to);
        if (endOfBand_ > 0) {
            --endOfBand_;
            return true;
        }
        while (k <= last_) {
            const int symbol = bits.symbol(*c.ac);
            if (symbol < 0) return false;
            const int zeros = symbol >> 4, length = symbol & 15;
            if (length == 0) {
                if (zeros < 15) {  // nothing more here, nor in some blocks that follow
                    if (zeros > 0 && !progressive_) return false;
                    endOfBand_ = (1 << zeros) - 1 + int(bits.take(zeros));
                    return true;
                }
                k += 16;
                continue;
            }
            k += zeros;
            if (k > last_) return false;
            to[kZigzag[k++]] = int16_t(bits.number(length) * (1 << low_));
        }
        return true;
    }

    /// One more binary digit for the numbers that are known, and new ones between them.
    bool refineBand(Bits& bits, const Huffman& table, int16_t* to) {
        const int one = 1 << low_;
        auto sharpen = [&](int16_t& v) {
            if (bits.take(1) && !(v & one)) v = int16_t(v > 0 ? v + one : v - one);
        };
        int k = first_;
        if (endOfBand_ > 0) {  // most blocks have nothing to refine
            int any = 0;
            for (int i = 1; i < 64; ++i) any |= to[i];
            if (any == 0) {
                --endOfBand_;
                return true;
            }
        }
        if (endOfBand_ == 0) {
            while (k <= last_) {
                const int symbol = bits.symbol(table);
                if (symbol < 0) return false;
                int zeros = symbol >> 4, fresh = 0;
                if ((symbol & 15) == 1) {
                    fresh = bits.take(1) ? one : -one;
                } else if ((symbol & 15) != 0) {
                    return false;
                } else if (zeros < 15) {
                    endOfBand_ = (1 << zeros) + int(bits.take(zeros));
                    break;
                }
                for (; k <= last_; ++k) {
                    int16_t& v = to[kZigzag[k]];
                    if (v != 0) {
                        sharpen(v);
                    } else if (zeros-- == 0) {
                        v = int16_t(fresh);
                        fresh = 0;
                        ++k;
                        break;
                    }
                }
                if (fresh != 0) return false;  // beyond the band
            }
        }
        if (endOfBand_ > 0) {
            for (; k <= last_; ++k) if (int16_t& v = to[kZigzag[k]]; v != 0) sharpen(v);
            --endOfBand_;
        }
        return true;
    }

    /// A row of a component in the size of the image. Between samples at half the size, those nearer count three times.
    void row(const Component& c, int y, std::vector<int>& sums, std::vector<uint8_t>& to) const {
        const int h = most_[0] / c.h, v = most_[1] / c.v;
        const size_t stride = size_t(c.across) * 8;
        const bool smooth = most_[0] % c.h == 0 && most_[1] % c.v == 0 && h <= 2 && v <= 2 && (h == 1 || c.width > 2);
        if (!smooth) {
            const uint8_t* from = &c.samples[size_t(y * c.v / most_[1]) * stride];
            for (int x = 0; x < width_; ++x) to[size_t(x)] = from[x * c.h / most_[0]];
            return;
        }
        const int near = y / v, far = v == 1 ? near : std::clamp(y % 2 ? near + 1 : near - 1, 0, c.height - 1);
        const uint8_t *a = &c.samples[size_t(near) * stride], *b = &c.samples[size_t(far) * stride];
        if (h == 1) {
            for (int x = 0; x < width_; ++x) to[size_t(x)] = v == 1 ? a[x] : uint8_t((a[x] * 3 + b[x] + (y % 2 ? 2 : 1)) >> 2);
            return;
        }
        const int shift = v == 1 ? 2 : 4, left = v == 1 ? 1 : 8, right = v == 1 ? 2 : 7;
        for (int x = 0; x < c.width; ++x) sums[size_t(x)] = v == 1 ? a[x] : a[x] * 3 + b[x];
        for (int x = 0; x < width_; ++x) {
            const int at = x / 2, other = std::clamp(x % 2 ? at + 1 : at - 1, 0, c.width - 1);
            to[size_t(x)] = uint8_t((sums[size_t(at)] * 3 + sums[size_t(other)] + (x % 2 ? right : left)) >> shift);
        }
    }

    void write(Image& out) const {
        const bool grey = components_.size() == 1;
        // YCbCr in every JFIF file. In others unless Adobe says otherwise, or the components are named so.
        const bool rgb = !grey && !jfif_ && (adobe_ ? !*adobe_ : components_[0].id == 'R' && components_[1].id == 'G' && components_[2].id == 'B');
        out = Image(uint32_t(width_), uint32_t(height_), grey ? 1 : 3);
        std::vector<int> sums(size_t(width_) + 16);
        std::vector<uint8_t> rows[3];
        for (auto& r : rows) r.resize(size_t(width_));
        for (int y = 0; y < height_; ++y) {
            for (size_t c = 0; c < components_.size(); ++c) row(components_[c], y, sums, rows[c]);
            uint8_t* to = &out.bytes[size_t(y) * size_t(width_) * out.channels];
            for (size_t x = 0; x < size_t(width_); ++x) {
                if (grey || rgb) {
                    for (size_t c = 0; c < out.channels; ++c) *to++ = rows[c][x];
                    continue;
                }
                const int light = rows[0][x], blue = rows[1][x] - 128, red = rows[2][x] - 128;
                for (const int v : {(91881 * red + 32768) >> 16, (-22554 * blue - 46802 * red + 32768) >> 16, (116130 * blue + 32768) >> 16}) *to++ = uint8_t(std::clamp(light + v, 0, 255));
            }
        }
    }

    const uint8_t* data_;
    size_t size_;
    std::array<std::array<uint16_t, 64>, 4> quantisation_{};
    Huffman huffman_[2][4];
    std::vector<Component> components_;
    int width_ = 0, height_ = 0, most_[2] = {1, 1}, units_[2] = {0, 0}, restartInterval_ = 0, scans_ = 0;
    bool progressive_ = false, jfif_ = false, refine_ = false;
    std::optional<bool> adobe_;  ///< whether the colours are YCbCr, if Adobe says so
    int first_ = 0, last_ = 63, low_ = 0, endOfBand_ = 0;  ///< of the scan
};

}  // namespace

bool decodeJpeg(const uint8_t* data, size_t size, Image& out, std::string* error) {
    Decoder decoder(data, size);
    if (decoder.decode(out)) return true;
    if (error) *error = decoder.error;
    return false;
}

}  // namespace optima
