// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
#include <cstring>
#include <vector>

#include "optima/optima.h"
#include "test_util.h"

using namespace optima;
using namespace optima::test;

OPTIMA_TEST(image, crc32_and_adler32_vectors) {
    const char* s = "123456789";
    CHECK_EQ(crc32(reinterpret_cast<const uint8_t*>(s), 9), 0xCBF43926u);
    const char* w = "Wikipedia";
    CHECK_EQ(adler32(reinterpret_cast<const uint8_t*>(w), 9), 0x11E60398u);
}

OPTIMA_TEST(image, zlib_deflate_inflate_roundtrip) {
    // Repetitive + random mixed data to exercise both LZ77 matches and literals.
    std::vector<uint8_t> src;
    for (int i = 0; i < 400; ++i) {
        const char* p = "optima-mesh-compression-test-pattern-";
        src.insert(src.end(), p, p + std::strlen(p));
    }
    Random rng(777);
    for (int i = 0; i < 4000; ++i) src.push_back(uint8_t(rng.next() & 0xFFu));

    for (bool compress : {false, true}) {
        std::vector<uint8_t> z, dst;
        zlibDeflate(src.data(), src.size(), z, compress);
        if (compress) CHECK(z.size() < src.size());
        CHECK(zlibInflate(z.data(), z.size(), dst));
        CHECK_EQ(dst.size(), src.size());
        CHECK(dst == src);
    }
}

OPTIMA_TEST(image, png_tga_bmp_roundtrip) {
    Image img(37, 29, 4, Image::SampleType::UInt8);
    for (uint32_t y = 0; y < img.height; ++y) {
        for (uint32_t x = 0; x < img.width; ++x) {
            Real px[4] = {Real(x) / Real(img.width - 1), Real(y) / Real(img.height - 1),
                          Real((x ^ y) & 255) / Real(255), Real(0.75)};
            img.setTexel(int(x), int(y), px);
        }
    }

    for (ImageFormat fmt : {ImageFormat::PNG, ImageFormat::TGA, ImageFormat::BMP}) {
        ImageSaveOptions so;
        so.format = fmt;
        so.forceChannels = 4;
        so.compress = true;
        std::vector<uint8_t> encoded;
        std::string err;
        CHECK(saveImage(img, fmt, so, encoded, &err));
        CHECK_EQ(static_cast<int>(detectImageFormat(encoded.data(), encoded.size())), static_cast<int>(fmt));

        Image decoded;
        ImageLoadOptions lo;
        lo.forceChannels = 4;
        CHECK(loadImage(encoded.data(), encoded.size(), decoded, lo, &err));
        CHECK_EQ(decoded.width, img.width);
        CHECK_EQ(decoded.height, img.height);
        CHECK_EQ(decoded.channels, 4u);
        CHECK(decoded.bytes == img.bytes);
    }
}
