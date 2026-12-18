// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "optima/math.h"

namespace optima {

/// Unpacked, row-major, interleaved image. Channels are stored either as 8-bit values
/// (0..255) or 16-bit values (0..65535) or 32-bit floats; all three are promoted to
/// floats in [0,1] (float images are used as stored) by `texel()`.
class Image {
public:
    enum class SampleType : uint8_t { UInt8, UInt16, Float32 };

    uint32_t width = 0, height = 0, channels = 0;
    SampleType type = SampleType::UInt8;
    std::vector<uint8_t> bytes;      ///< raw storage, row-major, tightly packed
    bool sRGB = false;               ///< colour values are gamma encoded (not for float data)

    Image() = default;
    Image(uint32_t w, uint32_t h, uint32_t ch, SampleType t = SampleType::UInt8);

    bool empty() const { return width == 0 || height == 0 || channels == 0; }
    size_t bytesPerPixel() const;
    size_t rowBytes() const { return size_t(width) * bytesPerPixel(); }
    size_t texelCount() const { return size_t(width) * height; }

    /// Float access: `out` receives `channels` values in the storage range
    /// ([0,1] for integer images). Coordinates are clamped.
    void texelClamped(int x, int y, Real* out) const;
    /// Bilinear sample in [0,1] UV space with wrap/clamp handled by `wrap`.
    void sampleBilinear(Real u, Real v, bool wrap, Real* out) const;
    void setTexel(int x, int y, const Real* in);

    /// Converts (in place) between sample types, scaling integer formats.
    void convertTo(SampleType t);
    /// Removes the alpha channel (or adds an opaque one) so `channels == 4`.
    void makeRGBA();
};

enum class ImageFormat { Unknown, PNG, TGA, BMP, JPEG, EXR };  ///< JPEG can be read only; EXR: single-part scanline

struct ImageLoadOptions {
    /// Force a channel count (1, 3 or 4) after loading; 0 keeps the file's layout.
    uint32_t forceChannels = 4;
};

struct ImageSaveOptions {
    ImageFormat format = ImageFormat::PNG;
    uint32_t forceChannels = 4;
    bool compress = true;  ///< PNG: use deflate (false writes stored, uncompressed blocks)
    bool halfFloats = true;  ///< EXR: 16-bit floats; false writes 32-bit ones
};

/// Detects the format from the file signature; Unknown for anything else.
ImageFormat detectImageFormat(const uint8_t* data, size_t size);
const char* imageFormatName(ImageFormat f);

/// Decodes an in-memory image (PNG, TGA, BMP, JPEG, EXR: uncompressed, ZIPS or ZIP). EXR gives floats, linear. Returns false and fills `error` on failure.
bool loadImage(const uint8_t* data, size_t size, Image& out, const ImageLoadOptions& options, std::string* error);
bool loadImageFile(const std::string& path, Image& out, const ImageLoadOptions& options, std::string* error);

/// Encodes `image` to a memory buffer. Returns false and fills `error` on failure.
bool saveImage(const Image& image, ImageFormat format, const ImageSaveOptions& options, std::vector<uint8_t>& out,
               std::string* error);
bool saveImageFile(const std::string& path, const Image& image, const ImageSaveOptions& options, std::string* error);

// ---------------------------------------------------------------- deflate (RFC 1950 / 1951)

/// Inflates a raw DEFLATE stream. `out` is appended to. Returns false on malformed input and when
/// the stream holds more than `maxOutput` bytes (a few hundred kilobytes can expand to gigabytes).
bool inflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out, size_t maxOutput = SIZE_MAX);
/// Inflates a zlib stream (2-byte header + DEFLATE + Adler-32).
bool zlibInflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out, size_t maxOutput = SIZE_MAX);
/// Deflates `data` into a zlib stream. With `compress == false` emits stored blocks.
void zlibDeflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out, bool compress = true);
uint32_t adler32(const uint8_t* data, size_t size, uint32_t seed = 1);
uint32_t crc32(const uint8_t* data, size_t size, uint32_t seed = 0);
/// 16-bit floats of EXR: rounded to the nearest, ties to even, and back.
uint16_t floatToHalf(float value);
float halfToFloat(uint16_t half);

}  // namespace optima
