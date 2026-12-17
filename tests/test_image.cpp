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

// Small files of many kinds; the checksums are those of the pixels that the reference decoder gives for them.
OPTIMA_TEST(image, jpeg_pixels_are_those_of_the_reference_decoder) {
    struct File { const char* base64; uint32_t width, height, channels, pixels; };
    const File files[] = {
        // progressive, colour at half the size both ways, restart markers
        {
        "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwzOko+MzZGNywtQFdBRkxOUlNSMj5aYVpQ"
        "YEpRUk//2wBDAQ4ODhMREyYVFSZPNS01T09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT0//wgARCAALABMD"
        "ASIAAhEBAxEB/8QAFgABAQEAAAAAAAAAAAAAAAAAAAUE/8QAFgEBAQEAAAAAAAAAAAAAAAAAAwEE/90ABAAB/9oADAMBAAIQAxAAAAGfpoaoH//Q"
        "Lo9f/8QAGhAAAgMBAQAAAAAAAAAAAAAAAAECAxESE//aAAgBAQABBQKNJ//QjSf/0fFH/9LEf//TxH//1OUf/8QAGBEAAgMAAAAAAAAAAAAAAAAA"
        "AAQBAhT/2gAIAQMBAT8BXZsf/9DVJ//EAB0RAAECBwAAAAAAAAAAAAAAAAABAwIRISJRYfD/2gAIAQIBAT8BcfWGeuof/9C7CH//xAAWEAEBAQAA"
        "AAAAAAAAAAAAAAAAITH/2gAIAQEABj8Cj//Qj//Rf//Sf//Tf//Ux//EABgQAQEBAQEAAAAAAAAAAAAAABEAATFh/9oACAEBAAE/IS5b/9AuW//R"
        "z3v/0gDC/9MAwv/UweL/2gAMAwEAAgADAAAAEGv/0A//xAAXEQADAQAAAAAAAAAAAAAAAAAAARFB/9oACAEDAQE/EHof/9BT0//EAB4RAAEDBAMA"
        "AAAAAAAAAAAAABEAAWEhMUFRodHw/9oACAECAQE/EKu1tg8JJgL/0PRn7X//xAAcEAACAgIDAAAAAAAAAAAAAAAAEQEhMaGRseH/2gAIAQEAAT8Q"
        "2oz/0NqM/9FGL4eH/9KKrbKo/9OKrbKo/9RF1n//2Q==",
         19, 11, 3, 0x7e734f39u},
        // baseline, colour at half the width
        {
        "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwzOko+MzZGNywtQFdBRkxOUlNSMj5aYVpQ"
        "YEpRUk//2wBDAQ4ODhMREyYVFSZPNS01T09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT0//wAARCAALABMD"
        "ASEAAhEBAxEB/8QAFwABAQEBAAAAAAAAAAAAAAAABQAEBv/EACIQAAEDAgcBAQAAAAAAAAAAAAIAERIBAwQFITEzUZEj4f/EABkBAAIDAQAAAAAA"
        "AAAAAAAAAAQGAgMFB//EACgRAAAEAwcEAwAAAAAAAAAAAAABAhEEEjEDBRMhQVGBFDJSYVOR8P/aAAwDAQACEQMRAD8A5/C5NHgGXbpPC5NHgGXb"
        "o1cVLLg5s8nt+56U0pyJ3dG78jaOS2GpqXn4pZWJd3yH+4DOUatgnS1bCMAoL7tok6WrYRgFBfdtFTHKNGNLlLK3p6ts+rVHNrtWo5cwoOHsRp8g"
        "8UiOnsfAvogxlaLao//Z",
         19, 11, 3, 0xa700aba4u},
        {
        "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwzOko+MzZGNywtQFdBRkxOUlNSMj5aYVpQ"
        "YEpRUk//wAALCAALABMBAREA/8QAFgABAQEAAAAAAAAAAAAAAAAABQQG/8QAIhAAAQMCBwEBAAAAAAAAAAAAAgAREgEDBAUhMTNRkSPh/9oACAEB"
        "AAA/AM/hcmjwDLt0nhcmjwDLt1aOS2GpqXn4k6WrYRgFBfdtEnS1bCMAoL7tolBw9iNPkHi//9k=",
         19, 11, 1, 0x17b47fe6u},
        // RGB with 16-bit tables and codes longer than 9 bits
        {
         "/9j/7gAOQWRvYmUAZAAAAAAA/9sAgxAH0AEsAAcH0AABASwH0AEsAAcABwABAAEAAQOEAAEDhAAHAAcABwABAAcBLAfQAAcH0AOEA4QABwABB9AB"
         "LAfQAAcABwOEB9AH0AAHAAcABwOEAAcAAQOEAAcABwAHAAcAAQfQASwDhAEsAAcBLAEsAAEBLAABASwAAQEsASwBLP/bAIMRASwDhAEsA4QAAQEs"
         "AAcBLAfQAAEDhAAHAAEDhAOEA4QAAQOEA4QAAQAHB9ABLAfQASwAAQfQAAcAAQOEAAcH0AEsB9AAAQEsA4QBLAfQASwBLAfQASwABwfQAAEBLAEs"
         "AAcAAQEsAAcDhAEsAAEBLAAHAAEH0AABASwABwfQA4T/2wCDEgABAAcAAQOEAAEH0AEsA4QAAQEsASwABwAHASwBLAOEAAcDhAOEA4QDhAEsB9AB"
         "LAfQASwABwOEAAcH0AAHAAcBLAAHB9AAAQEsB9ADhAOEB9AAAQAHA4QDhAOEASwH0AEsB9ABLAAHAAcDhAABAAEAAQEsA4QBLAOEB9ABLAEs/8EA"
         "EQgACAAIA1IiAEcRAUIRAv/EAB8AAAEFAQEBAQEBAAAAAAAAAAABAgMEBQYHCAkKC//EALUQAAIBAwMCBAMFBQQEAAABfQECAwAEEQUSITFBBhNR"
         "YQcicRQygZGhCCNCscEVUtHwJDNicoIJChYXGBkaJSYnKCkqNDU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6g4SFhoeIiYqS"
         "k5SVlpeYmZqio6Slpqeoqaqys7S1tre4ubrCw8TFxsfIycrS09TV1tfY2drh4uPk5ebn6Onq8fLz9PX29/j5+v/aAAwDUgBHAEIAAD8APsH/AAh3"
         "XUP2YPhlp3/CV/674a3nH+u+Jf3r3rb659q8J/ZreSDxB/y3/wCLsDXP+Egoooo/5Df/ADCcaf8A8hP/AEJ/+X3/AImG/wC9+GOuP9Lw32LbX3b4"
         "f/Yf/wCGpP8AkvH+lS/8fn/gXs84Z/4Qz/n4h/FvtdzqFf/Z",
         8, 8, 3, 0x619a2058u},
        // progressive, colour at a quarter and half of the width, a restart after each unit
        {
         "/9j/2wBDAAMCAgMCAgMDAwMEAwMEBQgFBQQEBQoHBwYIDAoMDAsKCwsNDhIQDQ4RDgsLEBYQERMUFRUVDA8XGBYUGBIUFRT/2wBDAQMEBAUEBQkF"
         "BQkUDQsNFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBT/wgARCAAFAAQDUkEARyEBQhEB/8QAFQABAQAA"
         "AAAAAAAAAAAAAAAAAAL/xAAWAQADAAAAAAAAAAAAAAAAAAAABQb/3QAEAAH/2gAMA1IARxBCEAAAAbFiL//EABcQAQADAAAAAAAAAAAAAAAAAAMB"
         "BAX/2gAIAVIAAQUC0Uikv//EABoRAAICAwAAAAAAAAAAAAAAAAECAAMyodH/2gAIAUIBAT8Ba9CcBrk//8QAHhEAAAQHAAAAAAAAAAAAAAAAAAMR"
         "EwECBAUSIdH/2gAIAUcBAT8Bp7E+VA1xF2mEvB//xAAbEAACAgMBAAAAAAAAAAAAAAABAgMRABIhYf/aAAgBUgAGPwJFuWTZA3Z3WvKUgZ//xAAZ"
         "EAEAAgMAAAAAAAAAAAAAAAABESFBUaH/2gAIAVIAAT8hEogWxYQqtcgP/9oADANSAEcAQgAAABAB/8QAFxEBAAMAAAAAAAAAAAAAAAAAAQBBUf/a"
         "AAgBQgEBPxBK3ZD/xAAZEQEBAQADAAAAAAAAAAAAAAABESEAUYH/2gAIAUcBAT8QgRngoXYKl9V7Xn//xAAWEAEBAQAAAAAAAAAAAAAAAAABEQD/"
         "2gAIAVIAAT8QEh+MNAAACQyoQYf/2Q==",
         4, 5, 3, 0x6b7d135fu},
        // one channel at full height and two at half
        {
         "/9j/7gAOQWRvYmUAZAAAAAAA/9sAQwAQCwwODAoQDg0OEhEQExgoGhgWFhgxIyUdKDozPTw5Mzg3QEhcTkBEV0U3OFBtUVdfYmdoZz5NcXlwZHhc"
         "ZWdj/8AAEQgACAAIA1ISAEcRAEISAP/EABYAAQEBAAAAAAAAAAAAAAAAAAAEBf/EAB8QAAIBBQADAQAAAAAAAAAAAAECBAADBQYRIUFhwf/aAAwD"
         "UgBHAEIAAD8Ar3HMJjoSwIp4xHPFKyomxZaY4UzGsqfVlFX8pvl7iQsXa+AgUr//2Q==",
         8, 8, 3, 0x0a39ceaau},
        // grey with a useless subsampling
        {
         "/9j/4AAQSkZJRgABAQAAAQABAAD/2wCDEACgAG4AeACMAHgAZACgAIwAggCMALQAqgCgAL4A8AGQAQQA8ADcANwA8AHqAV4BcgEiAZACRAH+AmIC"
         "WAI6Af4CMAImAoAC0AOYAwwCgAKoA2YCsgImAjADIARCAyoDZgO2A9QEBgQQBAYCbAMCBGoEugRgA+gEsAOYA/IEBgPe/8EACwgAZAADAQFEAP/E"
         "ABYAAQEBAAAAAAAAAAAAAAAAAAABAv/EAB8QAAICAQQDAAAAAAAAAAAAAAABEiECETFBUQMTIv/aAAgBAQAAPwB7OlRrXFUIrkRbsn07D8nSossV"
         "RmC5dmY5OxLJ7CemyLriqIsU0f/Z",
         3, 100, 1, 0x70111ad1u},
    };
    ImageLoadOptions asStored;
    asStored.forceChannels = 0;
    for (const File& file : files) {
        std::vector<uint8_t> bytes;
        CHECK(base64Decode(file.base64, bytes));
        Image image;
        std::string error;
        CHECK_MSG(loadImage(bytes.data(), bytes.size(), image, asStored, &error), error);
        CHECK(image.width == file.width && image.height == file.height && image.channels == file.channels);
        CHECK_EQ(crc32(image.bytes.data(), image.bytes.size()), file.pixels);

        // Cut off anywhere before the end, also between two passes, it is an error, and one that says so.
        for (size_t length = 4; length + 4 < bytes.size(); length += 3) {
            CHECK(!loadImage(bytes.data(), length, image, asStored, &error));
            CHECK(error.find("JPEG") != std::string::npos);
        }
        // A size that its data cannot fill is refused before any memory is taken.
        for (size_t i = 2; i + 9 < bytes.size(); ++i) {
            if (bytes[i] != 0xFF || bytes[i + 1] < 0xC0 || bytes[i + 1] > 0xC2) continue;
            std::vector<uint8_t> huge = bytes;
            std::fill_n(huge.begin() + std::ptrdiff_t(i) + 5, 4, uint8_t(0xFF));
            CHECK(!loadImage(huge.data(), huge.size(), image, asStored, &error));
            CHECK(error.find("too little data") != std::string::npos);
            break;
        }
    }
}
