// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
//
// OpenEXR, single-part scanline files: 16-bit (half) and 32-bit floats, uncompressed or ZIP. Written in ZIP
// blocks of 16 lines; read uncompressed, ZIPS and ZIP, half, float and 32-bit integer channels.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "optima/image.h"
#include "srgb.h"

namespace optima {

uint16_t floatToHalf(float value) {  // round to nearest, ties to even
    uint32_t f;
    std::memcpy(&f, &value, 4);
    const uint32_t sign = (f >> 16) & 0x8000u, rest = f & 0x7fffffffu;
    if (rest >= 0x7f800000u) return uint16_t(sign | 0x7c00u | (rest > 0x7f800000u ? 0x200u : 0u));  // infinity, not a number
    if (rest >= 0x477ff000u) return uint16_t(sign | 0x7c00u);  // rounds past the largest half
    if (rest < 0x38800000u) {  // below the smallest normal half: a multiple of 2^-24
        if (rest < 0x33000000u) return uint16_t(sign);
        const uint32_t mantissa = (rest & 0x7fffffu) | 0x800000u, shift = 126u - (rest >> 23), half = mantissa >> shift;
        const uint32_t left = mantissa & ((1u << shift) - 1u), middle = 1u << (shift - 1u);
        return uint16_t(sign | (half + (left > middle || (left == middle && (half & 1u)))));
    }
    const uint32_t half = ((rest - 0x38000000u) >> 13), left = rest & 0x1fffu;
    return uint16_t(sign | (half + (left > 0x1000u || (left == 0x1000u && (half & 1u)))));
}

float halfToFloat(uint16_t h) {
    const uint32_t sign = uint32_t(h & 0x8000u) << 16, exponent = (h >> 10) & 0x1fu, mantissa = h & 0x3ffu;
    uint32_t f;
    if (exponent == 31) f = sign | 0x7f800000u | (mantissa << 13);
    else if (exponent > 0) f = sign | ((exponent + 112u) << 23) | (mantissa << 13);
    else if (mantissa == 0) f = sign;
    else {
        int e = 0;  // shifts until the leading bit is where a normal one has it
        uint32_t m = mantissa;
        while (!(m & 0x400u)) {
            m <<= 1;
            --e;
        }
        f = sign | (uint32_t(e + 113) << 23) | ((m & 0x3ffu) << 13);
    }
    float out;
    std::memcpy(&out, &f, 4);
    return out;
}

namespace {

void put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int k = 0; k < 4; ++k) out.push_back(uint8_t(v >> (8 * k)));
}
uint32_t get32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t get64(const uint8_t* p) { return uint64_t(get32(p)) | uint64_t(get32(p + 4)) << 32; }

void attribute(std::vector<uint8_t>& out, const char* name, const char* type, const std::vector<uint8_t>& value) {
    out.insert(out.end(), name, name + std::strlen(name) + 1);
    out.insert(out.end(), type, type + std::strlen(type) + 1);
    put32(out, uint32_t(value.size()));
    out.insert(out.end(), value.begin(), value.end());
}

/// The predictor and the split into low and high bytes of ZIP, or back.
void reorder(std::vector<uint8_t>& data, bool encode) {
    const size_t n = data.size(), half = (n + 1) / 2;
    std::vector<uint8_t> t(n);
    if (encode) {
        for (size_t i = 0; i < n; ++i) t[i % 2 ? half + i / 2 : i / 2] = data[i];
        for (size_t i = n; i-- > 1;) t[i] = uint8_t(int(t[i]) - int(t[i - 1]) + 128);
        data.swap(t);
    } else {
        for (size_t i = 1; i < n; ++i) data[i] = uint8_t(int(data[i - 1]) + int(data[i]) - 128);
        for (size_t i = 0; i < n; ++i) t[i] = data[i % 2 ? half + i / 2 : i / 2];
        data.swap(t);
    }
}

}  // namespace

bool encodeExr(const Image& image, bool halfFloats, std::vector<uint8_t>& out, std::string* error) {
    if (image.empty() || image.channels > 4) {
        if (error) *error = "EXR: nothing to write";
        return false;
    }
    // Channels in the order of their names, as the format wants: A B G R, or A Y, the reverse of ours.
    const uint32_t channels = image.channels, colours = channels % 2 ? channels : channels - 1;
    auto nameOf = [&](uint32_t c) { return c >= colours ? "A" : channels <= 2 ? "Y" : c == 0 ? "R" : c == 1 ? "G" : "B"; };
    const bool linearise = image.sRGB && image.type != Image::SampleType::Float32;  // EXR holds light, not gamma

    out.clear();
    put32(out, 20000630u);  // magic number
    put32(out, 2u);         // version 2, single-part scanline
    std::vector<uint8_t> list;
    for (uint32_t c = channels; c-- > 0;) {
        list.insert(list.end(), nameOf(c), nameOf(c) + 2);
        put32(list, halfFloats ? 1u : 2u);  // HALF or FLOAT
        put32(list, 0u);                    // pLinear and reserved
        put32(list, 1u);
        put32(list, 1u);
    }
    list.push_back(0);
    attribute(out, "channels", "chlist", list);
    attribute(out, "compression", "compression", {3});  // ZIP, 16 lines
    std::vector<uint8_t> box;
    for (uint32_t v : {0u, 0u, image.width - 1, image.height - 1}) put32(box, v);
    attribute(out, "dataWindow", "box2i", box);
    attribute(out, "displayWindow", "box2i", box);
    attribute(out, "lineOrder", "lineOrder", {0});
    attribute(out, "pixelAspectRatio", "float", {0, 0, 0x80, 0x3f});
    attribute(out, "screenWindowCenter", "v2f", std::vector<uint8_t>(8, 0));
    attribute(out, "screenWindowWidth", "float", {0, 0, 0x80, 0x3f});
    out.push_back(0);

    const uint32_t blocks = (image.height + 15) / 16;
    const size_t table = out.size();
    out.resize(out.size() + size_t(blocks) * 8);
    std::vector<Real> row(size_t(image.width) * channels);
    for (uint32_t b = 0; b < blocks; ++b) {
        std::vector<uint8_t> raw, packed;
        for (uint32_t y = b * 16; y < std::min(image.height, b * 16 + 16); ++y) {
            for (uint32_t x = 0; x < image.width; ++x) image.texelClamped(int(x), int(y), &row[size_t(x) * channels]);
            for (uint32_t c = channels; c-- > 0;) {
                for (uint32_t x = 0; x < image.width; ++x) {
                    const Real* texel = &row[size_t(x) * channels];
                    // Colour is light, and in EXR multiplied by alpha.
                    const Real alpha = c < colours && colours < channels ? texel[channels - 1] : Real(1);
                    const float v = float((linearise && c < colours ? srgbToLinear(texel[c]) : texel[c]) * alpha);
                    if (halfFloats) {
                        const uint16_t h = floatToHalf(v);
                        raw.push_back(uint8_t(h));
                        raw.push_back(uint8_t(h >> 8));
                    } else {
                        uint32_t f;
                        std::memcpy(&f, &v, 4);
                        put32(raw, f);
                    }
                }
            }
        }
        const size_t size = raw.size();
        std::vector<uint8_t> ordered = raw;
        reorder(ordered, true);
        zlibDeflate(ordered.data(), ordered.size(), packed, true);
        const std::vector<uint8_t>& data = packed.size() < size ? packed : raw;  // not smaller: stored as it is
        const uint64_t at = out.size();
        for (int k = 0; k < 8; ++k) out[table + size_t(b) * 8 + size_t(k)] = uint8_t(at >> (8 * k));
        put32(out, b * 16);
        put32(out, uint32_t(data.size()));
        out.insert(out.end(), data.begin(), data.end());
    }
    return true;
}

bool decodeExr(const uint8_t* data, size_t size, Image& out, std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = std::string("EXR: ") + why;
        return false;
    };
    if (size < 8 || get32(data) != 20000630u) return fail("not an EXR file");
    const uint32_t version = get32(data + 4);
    if ((version & 0xffu) != 2 || (version & 0x1a00u)) return fail("only single-part scanline files can be read");
    const size_t longNames = (version & 0x400u) ? 256 : 32;
    struct Channel {
        std::string name;
        uint32_t type = 0;
    };
    std::vector<Channel> list;
    int compression = -1;
    int32_t box[4] = {0, 0, -1, -1};
    size_t at = 8;
    auto text = [&](std::string& s) {
        const void* end = std::memchr(data + at, 0, std::min(size - at, longNames + 1));
        if (!end) return false;
        s.assign(reinterpret_cast<const char*>(data + at), static_cast<const uint8_t*>(end) - (data + at));
        at += s.size() + 1;
        return true;
    };
    while (true) {
        if (at >= size) return fail("the header has no end");
        if (data[at] == 0) {
            ++at;
            break;
        }
        std::string name, type;
        if (!text(name) || !text(type) || size - at < 4) return fail("damaged header");
        const uint32_t length = get32(data + at);
        at += 4;
        if (length > size - at) return fail("damaged header");
        const uint8_t* value = data + at;
        if (name == "channels") {
            for (size_t p = 0; p < length && value[p] != 0;) {
                const void* end = std::memchr(value + p, 0, length - p);
                if (!end) return fail("damaged channel list");
                Channel c;
                c.name.assign(reinterpret_cast<const char*>(value + p), static_cast<const uint8_t*>(end) - (value + p));
                p += c.name.size() + 1;
                if (length - p < 16) return fail("damaged channel list");
                c.type = get32(value + p);
                if (get32(value + p + 8) != 1 || get32(value + p + 12) != 1) return fail("subsampled channels are not supported");
                if (c.type > 2) return fail("unknown channel type");
                p += 16;
                list.push_back(c);
            }
        } else if (name == "compression" && length == 1) {
            compression = value[0];
        } else if (name == "dataWindow" && length == 16) {
            for (int k = 0; k < 4; ++k) box[k] = int32_t(get32(value + 4 * k));
        }
        at += length;
    }
    if (list.empty()) return fail("no channels");
    if (compression != 0 && compression != 2 && compression != 3) return fail("only uncompressed, ZIPS and ZIP files can be read");
    const int64_t width = int64_t(box[2]) - box[0] + 1, height = int64_t(box[3]) - box[1] + 1;
    if (width <= 0 || height <= 0 || width > 65536 || height > 65536) return fail("bad data window");
    const uint32_t lines = compression == 3 ? 16 : 1, blocks = uint32_t((height + lines - 1) / lines);
    size_t pixelBytes = 0;
    for (const Channel& c : list) pixelBytes += c.type == 1 ? 2 : 4;
    const size_t lineBytes = pixelBytes * size_t(width);
    // Deflate makes at most 1032 bytes of one: a header cannot ask for more memory than its data can fill.
    const double total = double(lineBytes) * double(height);
    if (size - at < size_t(blocks) * 8 || total > 4e9 || total > double(size) * 1032) return fail("damaged file");

    // Where each channel goes: R G B A, or Y and A, ignoring others. Without such names, those of the first layer, as in
    // "diffuse.R".
    bool bare = false;
    for (const Channel& c : list) bare = bare || c.name == "R" || c.name == "G" || c.name == "B" || c.name == "Y";
    std::string layer;
    if (!bare) {
        for (const Channel& c : list) {
            if (const size_t dot = c.name.rfind('.'); dot != std::string::npos) {
                layer = c.name.substr(0, dot + 1);
                break;
            }
        }
    }
    std::vector<int> to(list.size());
    bool grey = false, colour = false, alpha = false;
    for (size_t i = 0; i < list.size(); ++i) {
        const std::string n = list[i].name.starts_with(layer) ? list[i].name.substr(layer.size()) : std::string();
        to[i] = n == "R" ? 0 : n == "G" ? 1 : n == "B" ? 2 : n == "A" ? 3 : n == "Y" ? 4 : -1;
        grey = grey || to[i] == 4;
        colour = colour || (to[i] >= 0 && to[i] < 3);
        alpha = alpha || to[i] == 3;
    }
    if (!grey && !colour) return fail("no colour or grey channel");
    const uint32_t channels = colour ? (alpha ? 4 : 3) : (alpha ? 2 : 1);
    out = Image(uint32_t(width), uint32_t(height), channels, Image::SampleType::Float32);
    float* pixels = reinterpret_cast<float*>(out.bytes.data());

    for (uint32_t b = 0; b < blocks; ++b) {
        const uint64_t offset = get64(data + at + size_t(b) * 8);
        if (offset > size || size - offset < 8) return fail("damaged block table");
        const int64_t first = int32_t(get32(data + offset)) - int64_t(box[1]);
        const uint32_t length = get32(data + offset + 4);
        if (length > size - offset - 8 || first < 0 || first >= height || first % lines) return fail("damaged block");
        const uint32_t count = uint32_t(std::min<int64_t>(lines, height - first));
        const size_t expected = lineBytes * count;
        const uint8_t* p = data + offset + 8;
        std::vector<uint8_t> inflated;
        if (length != expected) {  // equal: stored as it is
            if (compression == 0 || !zlibInflate(p, length, inflated, expected) || inflated.size() != expected) return fail("damaged block");
            reorder(inflated, false);
            p = inflated.data();
        }
        for (uint32_t line = 0; line < count; ++line) {
            const size_t y = size_t(first) + line;
            for (size_t i = 0; i < list.size(); ++i) {
                for (int64_t x = 0; x < width; ++x) {
                    float v;
                    if (list[i].type == 1) v = halfToFloat(uint16_t(p[0] | p[1] << 8)), p += 2;
                    else if (list[i].type == 2) std::memcpy(&v, p, 4), p += 4;
                    else v = float(get32(p)), p += 4;
                    if (to[i] < 0) continue;
                    float* texel = pixels + (y * size_t(width) + size_t(x)) * channels;
                    if (to[i] == 4) {
                        if (colour) continue;
                        texel[0] = v;
                    } else if (to[i] == 3) {
                        texel[channels - 1] = v;
                    } else {
                        texel[to[i]] = v;
                    }
                }
            }
        }
    }
    if (alpha) {  // colour as it is, not multiplied by alpha
        for (size_t i = 0; i < out.texelCount(); ++i) {
            float* texel = pixels + i * channels;
            if (texel[channels - 1] != 0) for (uint32_t c = 0; c + 1 < channels; ++c) texel[c] /= texel[channels - 1];
        }
    }
    return true;
}

}  // namespace optima
