// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/io.h"
#include "optima/simplify.h"
#include "fbx.h"
#include "optima/optima.h"  // versionString

#include <algorithm>
#include <cctype>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

#if defined(__APPLE__)
#include <xlocale.h>
#endif

namespace optima {

// ---------------------------------------------------------------- File I/O

/// Numbers in files have a decimal point, also when the program around the library has set a locale with a comma:
/// while this lives, the C functions of this thread know no other. (Streams have their own locale.)
class PlainNumbers {
public:
#if defined(_WIN32)
    PlainNumbers() : perThread_(_configthreadlocale(_ENABLE_PER_THREAD_LOCALE)), before_(std::setlocale(LC_NUMERIC, nullptr)) { std::setlocale(LC_NUMERIC, "C"); }
    ~PlainNumbers() {
        std::setlocale(LC_NUMERIC, before_.c_str());  // only numbers: file names depend on the rest
        _configthreadlocale(perThread_);
    }

private:
    int perThread_;
    std::string before_;
#else
    PlainNumbers() {
        static const locale_t plain = newlocale(LC_ALL_MASK, "C", locale_t(0));
        before_ = uselocale(plain);
    }
    ~PlainNumbers() { uselocale(before_); }

private:
    locale_t before_;
#endif
    PlainNumbers(const PlainNumbers&) = delete;
    PlainNumbers& operator=(const PlainNumbers&) = delete;
};

bool readFile(const std::string& path, std::vector<uint8_t>& out, std::string& error) {
    std::error_code ignored;
    if (!std::filesystem::is_regular_file(path, ignored)) {  // opening a pipe would wait for ever
        error = "cannot open file for reading: " + path;
        return false;
    }
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        error = "cannot open file for reading: " + path;
        return false;
    }
    std::streamsize sz = f.tellg();
    if (sz < 0) {
        error = "cannot determine file size: " + path;
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    if (sz > 0 && !f.read(reinterpret_cast<char*>(out.data()), sz)) {
        error = "failed reading file: " + path;
        return false;
    }
    return true;
}

bool writeFile(const std::string& path, const uint8_t* data, size_t size, std::string& error) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) {
        error = "cannot open file for writing: " + path;
        return false;
    }
    if (size > 0) f.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    f.close();  // flushes: a full disk is often only reported here
    if (!f) {
        error = "failed writing file: " + path;
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- Base64

std::string base64Encode(const uint8_t* data, size_t size) {
    static constexpr char kTab[65] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((size + 2) / 3) * 4);
    for (size_t i = 0; i < size; i += 3) {
        uint32_t v = uint32_t(data[i]) << 16;
        if (i + 1 < size) v |= uint32_t(data[i + 1]) << 8;
        if (i + 2 < size) v |= uint32_t(data[i + 2]);
        out.push_back(kTab[(v >> 18) & 63u]);
        out.push_back(kTab[(v >> 12) & 63u]);
        out.push_back(i + 1 < size ? kTab[(v >> 6) & 63u] : '=');
        out.push_back(i + 2 < size ? kTab[v & 63u] : '=');
    }
    return out;
}

bool base64Decode(const std::string& text, std::vector<uint8_t>& out) {
    static const int8_t kDec[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-2,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    };
    out.clear();
    out.reserve((text.size() * 3) / 4);
    uint32_t buf = 0;
    int bits = 0;
    for (unsigned char c : text) {
        if (std::isspace(c)) continue;
        int8_t v = kDec[c];
        if (v == -2) break;  // '='
        if (v < 0) return false;
        buf = (buf << 6) | uint32_t(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(uint8_t((buf >> bits) & 0xFFu));
        }
    }
    return true;
}

// ---------------------------------------------------------------- JSON

const Json* Json::find(const std::string& key) const {
    if (type != Type::Object) return nullptr;
    for (const auto& kv : members) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

Json& Json::set(const std::string& key, Json value) {
    type = Type::Object;
    for (auto& kv : members) {
        if (kv.first == key) {
            kv.second = std::move(value);
            return kv.second;
        }
    }
    members.emplace_back(key, std::move(value));
    return members.back().second;
}

double Json::getNumber(const std::string& key, double fallback) const {
    const Json* j = find(key);
    return (j && j->type == Type::Number) ? j->number : fallback;
}

const std::string& Json::getString(const std::string& key, const std::string& fallback) const {
    const Json* j = find(key);
    return (j && j->type == Type::String) ? j->text : fallback;
}

bool Json::getBool(const std::string& key, bool fallback) const {
    const Json* j = find(key);
    return (j && j->type == Type::Bool) ? j->boolean : fallback;
}

namespace {

void escapeJsonString(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", unsigned(c));
                    out += buf;
                } else {
                    out.push_back(char(c));
                }
        }
    }
    out.push_back('"');
}

void dumpJsonRec(const Json& j, int indent, int depth, std::string& out) {
    auto nl = [&](int d) {
        if (indent > 0) {
            out.push_back('\n');
            out.append(size_t(d * indent), ' ');
        }
    };
    switch (j.type) {
        case Json::Type::Null: out += "null"; break;
        case Json::Type::Bool: out += (j.boolean ? "true" : "false"); break;
        case Json::Type::Number: {
            if (!std::isfinite(j.number)) {
                out += "null";
            } else {
                double intPart = 0.0;
                if (std::modf(j.number, &intPart) == 0.0 && std::fabs(j.number) < 9e15) {
                    out += std::to_string(static_cast<long long>(j.number));
                } else {
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%.17g", j.number);
                    out += buf;
                }
            }
            break;
        }
        case Json::Type::String: escapeJsonString(j.text, out); break;
        case Json::Type::Array: {
            if (j.items.empty()) {
                out += "[]";
                break;
            }
            out.push_back('[');
            for (size_t i = 0; i < j.items.size(); ++i) {
                if (i > 0) out.push_back(',');
                nl(depth + 1);
                dumpJsonRec(j.items[i], indent, depth + 1, out);
            }
            nl(depth);
            out.push_back(']');
            break;
        }
        case Json::Type::Object: {
            if (j.members.empty()) {
                out += "{}";
                break;
            }
            out.push_back('{');
            for (size_t i = 0; i < j.members.size(); ++i) {
                if (i > 0) out.push_back(',');
                nl(depth + 1);
                escapeJsonString(j.members[i].first, out);
                out += (indent > 0 ? ": " : ":");
                dumpJsonRec(j.members[i].second, indent, depth + 1, out);
            }
            nl(depth);
            out.push_back('}');
            break;
        }
    }
}

struct JsonParser {
    const char* s;
    size_t len;
    size_t pos = 0;
    std::string& err;

    void skipWs() {
        while (pos < len && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r')) ++pos;
    }

    bool parseHex4(uint32_t& v) {
        if (pos + 4 > len) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s[pos++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') v |= uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= uint32_t(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    static void appendUtf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(char(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(char(0xC0 | (cp >> 6)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(char(0xE0 | (cp >> 12)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(char(0xF0 | (cp >> 18)));
            out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        }
    }

    bool parseString(std::string& out) {
        if (pos >= len || s[pos] != '"') { err = "expected '\"'"; return false; }
        ++pos;
        out.clear();
        while (pos < len) {
            char c = s[pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos >= len) { err = "unterminated escape"; return false; }
                char e = s[pos++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parseHex4(cp)) { err = "invalid \\u escape"; return false; }
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos + 6 <= len && s[pos] == '\\' && s[pos + 1] == 'u') {
                            pos += 2;
                            uint32_t lo = 0;
                            if (!parseHex4(lo)) { err = "invalid surrogate"; return false; }
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default: err = "unknown JSON escape"; return false;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "unterminated string";
        return false;
    }

    bool parseValue(Json& out, int depth) {
        if (depth > 128) { err = "JSON nesting too deep"; return false; }
        skipWs();
        if (pos >= len) { err = "unexpected end of JSON"; return false; }
        char c = s[pos];
        if (c == '{') {
            ++pos;
            out = Json::object();
            skipWs();
            if (pos < len && s[pos] == '}') { ++pos; return true; }
            for (;;) {
                skipWs();
                std::string key;
                if (!parseString(key)) return false;
                skipWs();
                if (pos >= len || s[pos] != ':') { err = "expected ':'"; return false; }
                ++pos;
                Json val;
                if (!parseValue(val, depth + 1)) return false;
                out.set(key, std::move(val));
                skipWs();
                if (pos < len && s[pos] == ',') { ++pos; continue; }
                if (pos < len && s[pos] == '}') { ++pos; return true; }
                err = "expected ',' or '}'";
                return false;
            }
        }
        if (c == '[') {
            ++pos;
            out = Json::array();
            skipWs();
            if (pos < len && s[pos] == ']') { ++pos; return true; }
            for (;;) {
                Json item;
                if (!parseValue(item, depth + 1)) return false;
                out.push(std::move(item));
                skipWs();
                if (pos < len && s[pos] == ',') { ++pos; continue; }
                if (pos < len && s[pos] == ']') { ++pos; return true; }
                err = "expected ',' or ']'";
                return false;
            }
        }
        if (c == '"') {
            std::string str;
            if (!parseString(str)) return false;
            out = Json::string(std::move(str));
            return true;
        }
        if (c == 't' && pos + 4 <= len && std::memcmp(s + pos, "true", 4) == 0) {
            pos += 4;
            out = Json::boolean_(true);
            return true;
        }
        if (c == 'f' && pos + 5 <= len && std::memcmp(s + pos, "false", 5) == 0) {
            pos += 5;
            out = Json::boolean_(false);
            return true;
        }
        if (c == 'n' && pos + 4 <= len && std::memcmp(s + pos, "null", 4) == 0) {
            pos += 4;
            out = Json::null();
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = pos;
            if (s[pos] == '-') ++pos;
            while (pos < len && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
            if (pos < len && s[pos] == '.') {
                ++pos;
                while (pos < len && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
            }
            if (pos < len && (s[pos] == 'e' || s[pos] == 'E')) {
                ++pos;
                if (pos < len && (s[pos] == '+' || s[pos] == '-')) ++pos;
                while (pos < len && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
            }
            std::string numStr(s + start, pos - start);
            char* endp = nullptr;
            double v = std::strtod(numStr.c_str(), &endp);
            if (!endp || endp != numStr.c_str() + numStr.size()) {
                err = "invalid JSON number";
                return false;
            }
            out = Json::number_(v);
            return true;
        }
        err = std::string("unexpected character in JSON: ") + c;
        return false;
    }
};

}  // namespace

std::string Json::dump(int indent) const {
    const PlainNumbers plain;
    std::string out;
    dumpJsonRec(*this, indent, 0, out);
    return out;
}

bool parseJson(const char* text, size_t length, Json& out, std::string& error) {
    const PlainNumbers plain;
    if (!text) { error = "null JSON input"; return false; }
    JsonParser p{text, length, 0, error};
    if (!p.parseValue(out, 0)) return false;
    p.skipWs();
    if (p.pos != length) {
        error = "trailing characters after JSON value";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- Format detection

/// Type of an image file, told by its first bytes; nullptr for anything else.
const char* imageMimeType(const std::vector<uint8_t>& b) {
    auto starts = [&](size_t at, const char* text, size_t n) { return b.size() >= at + n && std::memcmp(b.data() + at, text, n) == 0; };
    if (starts(0, "\x89PNG\r\n\x1a\n", 8)) return "image/png";
    if (starts(0, "\xFF\xD8\xFF", 3)) return "image/jpeg";
    if (starts(0, "RIFF", 4) && starts(8, "WEBP", 4)) return "image/webp";
    if (starts(0, "\xABKTX 20\xBB\r\n\x1a\n", 12)) return "image/ktx2";
    if (starts(4, "ftypavif", 8)) return "image/avif";
    if (starts(0, "DDS ", 4)) return "image/vnd-ms.dds";
    return nullptr;
}

bool appendPart(Mesh& out, Mesh& part) {
    auto whiten = [](Mesh& m) {
        auto& values = m.corner[size_t(m.requireAttribute(attr::kColor, 4))].data;
        std::fill(values.begin(), values.end(), Real(1));
    };
    const bool had = out.findAttribute(attr::kColor) >= 0, has = part.findAttribute(attr::kColor) >= 0;
    if (had && !has) whiten(part);
    if (!had && has && !out.empty()) whiten(out);
    return out.append(part);
}

bool hasFbx() {
#if OPTIMA_WITH_FBX
    return true;
#else
    return false;
#endif
}

#if !OPTIMA_WITH_FBX
bool loadFbx(const uint8_t*, size_t, const std::string&, Mesh&, MeshLoadInfo&, std::string& error) {
    error = "this build has no FBX; build optima with -DOPTIMA_FBX_SDK=<folder of the Autodesk FBX SDK>";
    return false;
}
bool saveFbx(const Mesh&, const MeshSaveOptions&, std::vector<uint8_t>&, std::string& error) {
    MeshLoadInfo none;
    Mesh mesh;
    return loadFbx(nullptr, 0, "", mesh, none, error);
}
#endif

const char* meshFormatName(MeshFormat f) {
    switch (f) {
        case MeshFormat::Obj: return "OBJ";
        case MeshFormat::Ply: return "PLY";
        case MeshFormat::Stl: return "STL";
        case MeshFormat::Glb: return "GLB";
        case MeshFormat::Gltf: return "glTF";
        case MeshFormat::Fbx: return "FBX";
        default: return "Unknown";
    }
}

MeshFormat meshFormatFromPath(const std::string& path) {
    auto dot = path.rfind('.');
    if (dot == std::string::npos) return MeshFormat::Unknown;
    std::string ext = path.substr(dot);
    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".obj") return MeshFormat::Obj;
    if (ext == ".ply") return MeshFormat::Ply;
    if (ext == ".stl") return MeshFormat::Stl;
    if (ext == ".glb") return MeshFormat::Glb;
    if (ext == ".gltf") return MeshFormat::Gltf;
    if (ext == ".fbx") return MeshFormat::Fbx;
    return MeshFormat::Unknown;
}

MeshFormat detectMeshFormat(const uint8_t* data, size_t size, const std::string& pathHint) {
    if (data && size >= 4) {
        if (std::memcmp(data, "glTF", 4) == 0) return MeshFormat::Glb;
        if (std::memcmp(data, "ply\n", 4) == 0 || (size >= 5 && std::memcmp(data, "ply\r\n", 5) == 0))
            return MeshFormat::Ply;
        // JSON object for .gltf
        size_t i = 0;
        while (i < size && std::isspace(data[i])) ++i;
        if (i < size && data[i] == '{') {
            MeshFormat h = meshFormatFromPath(pathHint);
            return h != MeshFormat::Unknown ? h : MeshFormat::Gltf;
        }
        // Binary STL size check: 80-byte header + 4-byte tri count + 50 * triCount
        if (size >= 84) {
            uint32_t n = uint32_t(data[80]) | (uint32_t(data[81]) << 8) |
                         (uint32_t(data[82]) << 16) | (uint32_t(data[83]) << 24);
            if (size_t(84) + size_t(n) * 50 == size && std::memcmp(data, "solid", 5) != 0) {
                return MeshFormat::Stl;
            }
        }
    }
    MeshFormat hint = meshFormatFromPath(pathHint);
    if (data && size >= 18 && std::memcmp(data, "Kaydara FBX Binary", 18) == 0) return MeshFormat::Fbx;
    if (hint != MeshFormat::Unknown) return hint;
    if (data && size >= 5 && std::memcmp(data, "solid", 5) == 0) return MeshFormat::Stl;
    return MeshFormat::Obj;
}

// ---------------------------------------------------------------- OBJ codec

namespace {

int resolveObjIndex(int raw, int count) {
    if (raw > 0) return raw - 1;
    if (raw < 0) return count + raw;
    return -1;
}

bool loadObj(const uint8_t* data, size_t size, Mesh& out, MeshLoadInfo& info, std::string& error) {
    out.clear();
    info.materials.clear();
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    std::unordered_map<std::string, Index> matMap;
    Index curMat = 0;
    bool hasAnyNormal = false, hasAnyUv = false, hasAnyMat = false;

    std::vector<int> fNormIdx;
    std::vector<int> fUvIdx;
    std::vector<Index> fMats;

    std::istringstream ss(std::string(reinterpret_cast<const char*>(data), size));
    ss.imbue(std::locale::classic());
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t s = 0;
        while (s < line.size() && std::isspace(static_cast<unsigned char>(line[s]))) ++s;
        if (s >= line.size() || line[s] == '#') continue;

        if (line.compare(s, 2, "v ") == 0 || line.compare(s, 2, "v\t") == 0) {
            float x = 0, y = 0, z = 0;
            if (std::sscanf(line.c_str() + s + 2, "%f %f %f", &x, &y, &z) == 3) {
                out.positions.push_back({x, y, z});
            }
        } else if (line.compare(s, 3, "vn ") == 0 || line.compare(s, 3, "vn\t") == 0) {
            float x = 0, y = 0, z = 0;
            if (std::sscanf(line.c_str() + s + 3, "%f %f %f", &x, &y, &z) == 3) {
                normals.push_back({x, y, z});
            }
        } else if (line.compare(s, 3, "vt ") == 0 || line.compare(s, 3, "vt\t") == 0) {
            float u = 0, v = 0;
            if (std::sscanf(line.c_str() + s + 3, "%f %f", &u, &v) == 2) {
                uvs.push_back({u, 1.0f - v});  // V points up in OBJ, down in a Mesh
            }
        } else if (line.compare(s, 7, "usemtl ") == 0) {
            std::string mname = line.substr(s + 7);
            while (!mname.empty() && std::isspace(static_cast<unsigned char>(mname.back()))) mname.pop_back();
            auto [it, ins] = matMap.emplace(mname, static_cast<Index>(info.materials.size()));
            if (ins) info.materials.push_back(mname);
            curMat = it->second;
            hasAnyMat = true;
        } else if (line.compare(s, 2, "f ") == 0 || line.compare(s, 2, "f\t") == 0) {
            std::istringstream fs(line.substr(s + 2));
            std::string tok;
            std::vector<int> pv, pt, pn;
            while (fs >> tok) {
                int vi = 0, ti = 0, ni = 0;
                size_t p1 = tok.find('/');
                if (p1 == std::string::npos) {
                    vi = std::atoi(tok.c_str());
                } else {
                    vi = std::atoi(tok.substr(0, p1).c_str());
                    size_t p2 = tok.find('/', p1 + 1);
                    if (p2 == std::string::npos) {
                        ti = std::atoi(tok.substr(p1 + 1).c_str());
                    } else {
                        if (p2 > p1 + 1) ti = std::atoi(tok.substr(p1 + 1, p2 - p1 - 1).c_str());
                        if (p2 + 1 < tok.size()) ni = std::atoi(tok.substr(p2 + 1).c_str());
                    }
                }
                pv.push_back(resolveObjIndex(vi, int(out.positions.size())));
                pt.push_back(ti != 0 ? resolveObjIndex(ti, int(uvs.size())) : -1);
                pn.push_back(ni != 0 ? resolveObjIndex(ni, int(normals.size())) : -1);
            }
            if (pv.size() < 3) continue;
            for (size_t k = 1; k + 1 < pv.size(); ++k) {
                int i0 = pv[0], i1 = pv[k], i2 = pv[k + 1];
                if (i0 < 0 || i1 < 0 || i2 < 0 ||
                    i0 >= int(out.positions.size()) || i1 >= int(out.positions.size()) ||
                    i2 >= int(out.positions.size())) {
                    continue;
                }
                out.indices.push_back(Index(i0));
                out.indices.push_back(Index(i1));
                out.indices.push_back(Index(i2));
                fUvIdx.push_back(pt[0]); fUvIdx.push_back(pt[k]); fUvIdx.push_back(pt[k + 1]);
                fNormIdx.push_back(pn[0]); fNormIdx.push_back(pn[k]); fNormIdx.push_back(pn[k + 1]);
                if (pt[0] >= 0 || pt[k] >= 0 || pt[k + 1] >= 0) hasAnyUv = true;
                if (pn[0] >= 0 || pn[k] >= 0 || pn[k + 1] >= 0) hasAnyNormal = true;
                fMats.push_back(curMat);
            }
        }
    }

    const Index tCount = out.triangleCount();
    if (hasAnyMat) out.materials = std::move(fMats);
    if (hasAnyNormal) {
        int ni = out.requireAttribute(attr::kNormal, 3);
        for (Index c = 0; c < tCount * 3; ++c) {
            int idx = fNormIdx[c];
            if (idx >= 0 && idx < int(normals.size())) {
                Real* dst = out.corner[ni].at(c / 3, c % 3);
                dst[0] = normals[idx].x; dst[1] = normals[idx].y; dst[2] = normals[idx].z;
            }
        }
    }
    if (hasAnyUv) {
        int ui = out.requireAttribute(attr::kUv, 2);
        for (Index c = 0; c < tCount * 3; ++c) {
            int idx = fUvIdx[c];
            if (idx >= 0 && idx < int(uvs.size())) {
                Real* dst = out.corner[ui].at(c / 3, c % 3);
                dst[0] = uvs[idx].x; dst[1] = uvs[idx].y;
            }
        }
    }
    (void)error;
    return true;
}

bool saveObj(const Mesh& mesh, const MeshSaveOptions& options, std::vector<uint8_t>& out, std::string& error) {
    std::ostringstream ss;
    ss.imbue(std::locale::classic());
    ss << "# optima OBJ\n";
    if (!options.name.empty()) ss << "o " << options.name << "\n";
    ss << std::setprecision(9);
    for (const Vec3& p : mesh.positions) {
        ss << "v " << p.x << " " << p.y << " " << p.z << "\n";
    }
    int uvIdx = options.writeUvs ? mesh.findAttribute(attr::kUv) : -1;
    int normIdx = options.writeNormals ? mesh.findAttribute(attr::kNormal) : -1;
    const Index tCount = mesh.triangleCount();
    if (uvIdx >= 0 && mesh.corner[uvIdx].dim == 2) {
        const auto& a = mesh.corner[uvIdx];
        for (Index c = 0; c < tCount * 3; ++c) {
            const Real* p = a.at(c / 3, c % 3);
            ss << "vt " << p[0] << " " << Real(1) - p[1] << "\n";
        }
    } else {
        uvIdx = -1;
    }
    if (normIdx >= 0 && mesh.corner[normIdx].dim == 3) {
        const auto& a = mesh.corner[normIdx];
        for (Index c = 0; c < tCount * 3; ++c) {
            const Real* p = a.at(c / 3, c % 3);
            ss << "vn " << p[0] << " " << p[1] << " " << p[2] << "\n";
        }
    } else {
        normIdx = -1;
    }

    Index lastMat = kInvalidIndex;
    const bool hasMat = mesh.materials.size() == tCount;
    for (Index t = 0; t < tCount; ++t) {
        if (hasMat && mesh.materials[t] != lastMat) {
            lastMat = mesh.materials[t];
            std::string mname = (lastMat < options.materials.size() && !options.materials[lastMat].empty())
                                    ? options.materials[lastMat]
                                    : ("mat_" + std::to_string(lastMat));
            ss << "usemtl " << mname << "\n";
        }
        ss << "f";
        for (uint32_t k = 0; k < 3; ++k) {
            Index vi = mesh.indices[t * 3 + k] + 1;
            Index ci = t * 3 + k + 1;
            ss << " " << vi;
            if (uvIdx >= 0 && normIdx >= 0) ss << "/" << ci << "/" << ci;
            else if (uvIdx >= 0) ss << "/" << ci;
            else if (normIdx >= 0) ss << "//" << ci;
        }
        ss << "\n";
    }
    std::string text = ss.str();
    out.assign(text.begin(), text.end());
    (void)error;
    return true;
}

// ---------------------------------------------------------------- PLY codec

enum class PlyType { I8, U8, I16, U16, I32, U32, F32, F64 };

size_t plyTypeSize(PlyType t) {
    switch (t) {
        case PlyType::I8: case PlyType::U8: return 1;
        case PlyType::I16: case PlyType::U16: return 2;
        case PlyType::I32: case PlyType::U32: case PlyType::F32: return 4;
        case PlyType::F64: return 8;
    }
    return 0;
}

bool parsePlyType(const std::string& s, PlyType& t) {
    if (s == "char" || s == "int8") { t = PlyType::I8; return true; }
    if (s == "uchar" || s == "uint8") { t = PlyType::U8; return true; }
    if (s == "short" || s == "int16") { t = PlyType::I16; return true; }
    if (s == "ushort" || s == "uint16") { t = PlyType::U16; return true; }
    if (s == "int" || s == "int32") { t = PlyType::I32; return true; }
    if (s == "uint" || s == "uint32") { t = PlyType::U32; return true; }
    if (s == "float" || s == "float32") { t = PlyType::F32; return true; }
    if (s == "double" || s == "float64") { t = PlyType::F64; return true; }
    return false;
}

bool readPlyValBin(const uint8_t* data, size_t size, size_t& pos, PlyType t, double& out) {
    size_t sz = plyTypeSize(t);
    if (pos + sz > size) return false;
    const uint8_t* p = data + pos;
    pos += sz;
    switch (t) {
        case PlyType::I8: out = double(static_cast<int8_t>(p[0])); break;
        case PlyType::U8: out = double(p[0]); break;
        case PlyType::I16: { int16_t v; std::memcpy(&v, p, 2); out = double(v); break; }
        case PlyType::U16: { uint16_t v; std::memcpy(&v, p, 2); out = double(v); break; }
        case PlyType::I32: { int32_t v; std::memcpy(&v, p, 4); out = double(v); break; }
        case PlyType::U32: { uint32_t v; std::memcpy(&v, p, 4); out = double(v); break; }
        case PlyType::F32: { float v; std::memcpy(&v, p, 4); out = double(v); break; }
        case PlyType::F64: { double v; std::memcpy(&v, p, 8); out = v; break; }
    }
    return true;
}

/// Vertex index stored as a number in a file; anything a 32-bit index cannot hold becomes
/// kInvalidIndex, which loadMesh rejects.
Index indexFromNumber(double v) {
    return v >= 0 && v < double(kInvalidIndex) ? Index(v) : kInvalidIndex;
}

bool loadPly(const uint8_t* data, size_t size, Mesh& out, std::string& error) {
    out.clear();
    // Every element and every list entry takes at least one byte, so larger counts are damage.
    auto plausible = [&](double count) { return count >= 0 && count <= double(size); };
    // Locate end_header line.
    const char* text = reinterpret_cast<const char*>(data);
    size_t pos = 0;
    bool isBinary = false;
    struct Prop {
        std::string name;
        bool isList = false;
        PlyType countType = PlyType::U8;
        PlyType valType = PlyType::F32;
    };
    struct Elem {
        std::string name;
        size_t count = 0;
        std::vector<Prop> props;
    };
    std::vector<Elem> elems;

    bool foundEnd = false;
    while (pos < size) {
        size_t nl = pos;
        while (nl < size && text[nl] != '\n') ++nl;
        std::string line(text + pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        pos = (nl < size) ? nl + 1 : size;

        std::istringstream ls(line);
        ls.imbue(std::locale::classic());
        std::string tok;
        if (!(ls >> tok)) continue;
        if (tok == "end_header") { foundEnd = true; break; }
        if (tok == "format") {
            std::string fmt;
            ls >> fmt;
            if (fmt == "binary_little_endian") isBinary = true;
            else if (fmt != "ascii") { error = "unsupported PLY format: " + fmt; return false; }
        } else if (tok == "element") {
            Elem e;
            ls >> e.name >> e.count;
            if (!ls || !plausible(double(e.count))) { error = "PLY element count exceeds the file size"; return false; }
            elems.push_back(std::move(e));
        } else if (tok == "property" && !elems.empty()) {
            Prop p;
            std::string t1;
            ls >> t1;
            if (t1 == "list") {
                p.isList = true;
                std::string ct, vt;
                ls >> ct >> vt >> p.name;
                if (!parsePlyType(ct, p.countType) || !parsePlyType(vt, p.valType)) return false;
            } else {
                if (!parsePlyType(t1, p.valType)) return false;
                ls >> p.name;
            }
            elems.back().props.push_back(std::move(p));
        }
    }
    if (!foundEnd) { error = "PLY missing end_header"; return false; }

    std::vector<Vec3> vNorm;
    std::vector<Vec2> vUv;
    bool hasN = false, hasUv = false;

    std::istringstream asciiStream;
    asciiStream.imbue(std::locale::classic());
    if (!isBinary) asciiStream.str(std::string(text + pos, size - pos));

    for (const Elem& e : elems) {
        if (e.name == "vertex") {
            out.positions.resize(e.count);
            for (const Prop& p : e.props) {
                if (p.name == "nx") hasN = true;
                if (p.name == "u" || p.name == "s") hasUv = true;
            }
            if (hasN) vNorm.assign(e.count, Vec3::zero());
            if (hasUv) vUv.assign(e.count, Vec2{0, 1});

            for (size_t i = 0; i < e.count; ++i) {
                for (const Prop& p : e.props) {
                    if (p.isList) {
                        double cnt = 0;
                        if (isBinary) {
                            if (!readPlyValBin(data, size, pos, p.countType, cnt) || !plausible(cnt)) return false;
                            for (size_t k = 0; k < size_t(cnt); ++k) {
                                double dummy;
                                if (!readPlyValBin(data, size, pos, p.valType, dummy)) return false;
                            }
                        } else {
                            if (!(asciiStream >> cnt) || !plausible(cnt)) return false;
                            for (size_t k = 0; k < size_t(cnt); ++k) {
                                double dummy;
                                if (!(asciiStream >> dummy)) return false;
                            }
                        }
                        continue;
                    }
                    double v = 0;
                    if (isBinary) {
                        if (!readPlyValBin(data, size, pos, p.valType, v)) return false;
                    } else {
                        if (!(asciiStream >> v)) return false;
                    }
                    if (p.name == "x") out.positions[i].x = Real(v);
                    else if (p.name == "y") out.positions[i].y = Real(v);
                    else if (p.name == "z") out.positions[i].z = Real(v);
                    else if (hasN && p.name == "nx") vNorm[i].x = Real(v);
                    else if (hasN && p.name == "ny") vNorm[i].y = Real(v);
                    else if (hasN && p.name == "nz") vNorm[i].z = Real(v);
                    else if (hasUv && (p.name == "u" || p.name == "s")) vUv[i].x = Real(v);
                    else if (hasUv && (p.name == "v" || p.name == "t")) vUv[i].y = Real(1) - Real(v);  // as OBJ
                }
            }
        } else if (e.name == "face") {
            for (size_t i = 0; i < e.count; ++i) {
                for (const Prop& p : e.props) {
                    if (p.isList) {
                        double cnt = 0;
                        if (isBinary) {
                            if (!readPlyValBin(data, size, pos, p.countType, cnt)) return false;
                        } else {
                            if (!(asciiStream >> cnt)) return false;
                        }
                        if (!plausible(cnt)) return false;
                        std::vector<Index> poly;
                        poly.reserve(size_t(cnt));
                        for (size_t k = 0; k < size_t(cnt); ++k) {
                            double idx = 0;
                            if (isBinary) {
                                if (!readPlyValBin(data, size, pos, p.valType, idx)) return false;
                            } else {
                                if (!(asciiStream >> idx)) return false;
                            }
                            poly.push_back(indexFromNumber(idx));
                        }
                        if (p.name == "vertex_indices" || p.name == "vertex_index") {
                            for (size_t k = 1; k + 1 < poly.size(); ++k) {
                                out.indices.push_back(poly[0]);
                                out.indices.push_back(poly[k]);
                                out.indices.push_back(poly[k + 1]);
                            }
                        }
                    } else {
                        double dummy = 0;
                        if (isBinary) {
                            if (!readPlyValBin(data, size, pos, p.valType, dummy)) return false;
                        } else {
                            if (!(asciiStream >> dummy)) return false;
                        }
                    }
                }
            }
        } else {
            // Skip unknown elements.
            for (size_t i = 0; i < e.count; ++i) {
                for (const Prop& p : e.props) {
                    if (p.isList) {
                        double cnt = 0;
                        if (isBinary) { if (!readPlyValBin(data, size, pos, p.countType, cnt)) return false; }
                        else { if (!(asciiStream >> cnt)) return false; }
                        if (!plausible(cnt)) return false;
                        for (size_t k = 0; k < size_t(cnt); ++k) {
                            double d = 0;
                            if (isBinary) { if (!readPlyValBin(data, size, pos, p.valType, d)) return false; }
                            else { if (!(asciiStream >> d)) return false; }
                        }
                    } else {
                        double d = 0;
                        if (isBinary) { if (!readPlyValBin(data, size, pos, p.valType, d)) return false; }
                        else { if (!(asciiStream >> d)) return false; }
                    }
                }
            }
        }
    }

    const Index tCount = out.triangleCount();
    if (hasN) {
        int ni = out.requireAttribute(attr::kNormal, 3);
        for (Index c = 0; c < tCount * 3; ++c) {
            Index vi = out.indices[c];
            if (vi < vNorm.size()) {
                Real* dst = out.corner[ni].at(c / 3, c % 3);
                dst[0] = vNorm[vi].x; dst[1] = vNorm[vi].y; dst[2] = vNorm[vi].z;
            }
        }
    }
    if (hasUv) {
        int ui = out.requireAttribute(attr::kUv, 2);
        for (Index c = 0; c < tCount * 3; ++c) {
            Index vi = out.indices[c];
            if (vi < vUv.size()) {
                Real* dst = out.corner[ui].at(c / 3, c % 3);
                dst[0] = vUv[vi].x; dst[1] = vUv[vi].y;
            }
        }
    }
    return true;
}

bool savePly(const Mesh& mesh, const MeshSaveOptions& options, std::vector<uint8_t>& out, std::string& error) {
    // Pack per-corner attributes to per-vertex if writing normals or UVs.
    Mesh packed = mesh;
    if (!options.writeNormals) packed.removeAttribute(attr::kNormal);
    if (!options.writeUvs) packed.removeAttribute(attr::kUv);
    int ni = packed.findAttribute(attr::kNormal);
    int ui = packed.findAttribute(attr::kUv);
    if (ni >= 0 || ui >= 0) splitVertexSeams(packed);

    std::vector<Vec3> vNorm;
    std::vector<Vec2> vUv;
    if (ni >= 0 && packed.corner[ni].dim == 3) {
        vNorm.assign(packed.vertexCount(), Vec3::zero());
        for (Index c = 0; c < packed.triangleCount() * 3; ++c) {
            Index v = packed.indices[c];
            const Real* p = packed.corner[ni].at(c / 3, c % 3);
            vNorm[v] = {p[0], p[1], p[2]};
        }
    } else {
        ni = -1;
    }
    if (ui >= 0 && packed.corner[ui].dim == 2) {
        vUv.assign(packed.vertexCount(), Vec2{0, 0});
        for (Index c = 0; c < packed.triangleCount() * 3; ++c) {
            Index v = packed.indices[c];
            const Real* p = packed.corner[ui].at(c / 3, c % 3);
            vUv[v] = {p[0], Real(1) - p[1]};
        }
    } else {
        ui = -1;
    }

    std::ostringstream hdr;
    hdr.imbue(std::locale::classic());
    hdr << "ply\n";
    hdr << (options.binary ? "format binary_little_endian 1.0\n" : "format ascii 1.0\n");
    hdr << "element vertex " << packed.vertexCount() << "\n";
    hdr << "property float x\nproperty float y\nproperty float z\n";
    if (ni >= 0) hdr << "property float nx\nproperty float ny\nproperty float nz\n";
    if (ui >= 0) hdr << "property float u\nproperty float v\n";
    hdr << "element face " << packed.triangleCount() << "\n";
    hdr << "property list uchar int vertex_indices\n";
    hdr << "end_header\n";

    std::string h = hdr.str();
    out.assign(h.begin(), h.end());

    if (options.binary) {
        auto pushRaw = [&](const void* p, size_t n) {
            const auto* b = static_cast<const uint8_t*>(p);
            out.insert(out.end(), b, b + n);
        };
        for (Index i = 0; i < packed.vertexCount(); ++i) {
            float xyz[3] = {packed.positions[i].x, packed.positions[i].y, packed.positions[i].z};
            pushRaw(xyz, 12);
            if (ni >= 0) {
                float n[3] = {vNorm[i].x, vNorm[i].y, vNorm[i].z};
                pushRaw(n, 12);
            }
            if (ui >= 0) {
                float uv[2] = {vUv[i].x, vUv[i].y};
                pushRaw(uv, 8);
            }
        }
        for (Index t = 0; t < packed.triangleCount(); ++t) {
            uint8_t cnt = 3;
            int32_t idx[3] = {int32_t(packed.indices[t * 3]), int32_t(packed.indices[t * 3 + 1]),
                              int32_t(packed.indices[t * 3 + 2])};
            pushRaw(&cnt, 1);
            pushRaw(idx, 12);
        }
    } else {
        std::ostringstream body;
        body.imbue(std::locale::classic());
        body << std::setprecision(9);
        for (Index i = 0; i < packed.vertexCount(); ++i) {
            body << packed.positions[i].x << " " << packed.positions[i].y << " " << packed.positions[i].z;
            if (ni >= 0) body << " " << vNorm[i].x << " " << vNorm[i].y << " " << vNorm[i].z;
            if (ui >= 0) body << " " << vUv[i].x << " " << vUv[i].y;
            body << "\n";
        }
        for (Index t = 0; t < packed.triangleCount(); ++t) {
            body << "3 " << packed.indices[t * 3] << " " << packed.indices[t * 3 + 1] << " "
                 << packed.indices[t * 3 + 2] << "\n";
        }
        std::string b = body.str();
        out.insert(out.end(), b.begin(), b.end());
    }
    (void)error;
    return true;
}

// ---------------------------------------------------------------- STL codec

bool loadStl(const uint8_t* data, size_t size, Mesh& out) {
    out.clear();
    bool tryBinary = false;
    if (size >= 84) {
        uint32_t n = uint32_t(data[80]) | (uint32_t(data[81]) << 8) |
                     (uint32_t(data[82]) << 16) | (uint32_t(data[83]) << 24);
        if (size_t(84) + size_t(n) * 50 == size && std::memcmp(data, "solid", 5) != 0) tryBinary = true;
    }

    if (tryBinary) {
        uint32_t n = uint32_t(data[80]) | (uint32_t(data[81]) << 8) |
                     (uint32_t(data[82]) << 16) | (uint32_t(data[83]) << 24);
        out.positions.reserve(size_t(n) * 3);
        out.indices.reserve(size_t(n) * 3);
        for (uint32_t t = 0; t < n; ++t) {
            const uint8_t* p = data + 84 + size_t(t) * 50 + 12;  // skip normal
            for (int k = 0; k < 3; ++k) {
                float v[3];
                std::memcpy(v, p + k * 12, 12);
                out.indices.push_back(out.addVertex({v[0], v[1], v[2]}));
            }
        }
    } else {
        std::istringstream ss(std::string(reinterpret_cast<const char*>(data), size));
        ss.imbue(std::locale::classic());
        std::string tok;
        std::vector<Vec3> verts;
        while (ss >> tok) {
            if (tok == "vertex") {
                double x = 0, y = 0, z = 0;  // a stream of floats stops at numbers below 1e-38
                if (ss >> x >> y >> z) verts.push_back({Real(x), Real(y), Real(z)});
                if (verts.size() == 3) {
                    Index a = out.addVertex(verts[0]);
                    Index b = out.addVertex(verts[1]);
                    Index c = out.addVertex(verts[2]);
                    out.indices.push_back(a);
                    out.indices.push_back(b);
                    out.indices.push_back(c);
                    verts.clear();
                }
            }
        }
    }
    return true;
}

bool saveStl(const Mesh& mesh, const MeshSaveOptions& options, std::vector<uint8_t>& out, std::string& error) {
    const Index tCount = mesh.triangleCount();
    if (options.binary) {
        out.assign(84 + size_t(tCount) * 50, 0);
        const char* hdr = "optima binary STL";
        std::memcpy(out.data(), hdr, std::strlen(hdr));
        uint32_t n = tCount;
        std::memcpy(out.data() + 80, &n, 4);
        for (Index t = 0; t < tCount; ++t) {
            Vec3 a = mesh.positions[mesh.indices[t * 3]];
            Vec3 b = mesh.positions[mesh.indices[t * 3 + 1]];
            Vec3 c = mesh.positions[mesh.indices[t * 3 + 2]];
            Vec3 fn = normalize(triangleNormal(a, b, c));
            uint8_t* dst = out.data() + 84 + size_t(t) * 50;
            float buf[12] = {fn.x, fn.y, fn.z, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z};
            std::memcpy(dst, buf, 48);
        }
    } else {
        std::ostringstream ss;
        ss.imbue(std::locale::classic());
        ss << "solid " << (options.name.empty() ? "mesh" : options.name) << "\n";
        ss << std::setprecision(9);
        for (Index t = 0; t < tCount; ++t) {
            Vec3 a = mesh.positions[mesh.indices[t * 3]];
            Vec3 b = mesh.positions[mesh.indices[t * 3 + 1]];
            Vec3 c = mesh.positions[mesh.indices[t * 3 + 2]];
            Vec3 fn = normalize(triangleNormal(a, b, c));
            ss << "  facet normal " << fn.x << " " << fn.y << " " << fn.z << "\n";
            ss << "    outer loop\n";
            ss << "      vertex " << a.x << " " << a.y << " " << a.z << "\n";
            ss << "      vertex " << b.x << " " << b.y << " " << b.z << "\n";
            ss << "      vertex " << c.x << " " << c.y << " " << c.z << "\n";
            ss << "    endloop\n  endfacet\n";
        }
        ss << "endsolid " << (options.name.empty() ? "mesh" : options.name) << "\n";
        std::string s = ss.str();
        out.assign(s.begin(), s.end());
    }
    (void)error;
    return true;
}

// ---------------------------------------------------------------- glTF 2.0 / GLB codec

struct Mat4 {
    double m[16]{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};  // column-major (glTF convention)

    static Mat4 mul(const Mat4& a, const Mat4& b) {
        Mat4 r{};
        for (int c = 0; c < 4; ++c)
            for (int row = 0; row < 4; ++row) {
                double s = 0;
                for (int k = 0; k < 4; ++k) s += a.m[k * 4 + row] * b.m[c * 4 + k];
                r.m[c * 4 + row] = s;
            }
        return r;
    }

    Vec3 transformPoint(Vec3 p) const {
        return {Real(m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]),
                Real(m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]),
                Real(m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14])};
    }

    /// True when the 3x3 part has a negative determinant and so turns the surface inside out.
    bool mirrors() const {
        return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) +
                   m[8] * (m[1] * m[6] - m[5] * m[2]) < 0;
    }

    Vec3 transformNormal(Vec3 n) const {
        // Upper-left 3x3 inverse-transpose via the cofactor matrix, which is det times that: a mirroring
        // transform needs the sign taken out again.
        double a00 = m[0], a01 = m[4], a02 = m[8];
        double a10 = m[1], a11 = m[5], a12 = m[9];
        double a20 = m[2], a21 = m[6], a22 = m[10];
        double c00 = a11 * a22 - a12 * a21, c01 = -(a10 * a22 - a12 * a20), c02 = a10 * a21 - a11 * a20;
        double c10 = -(a01 * a22 - a02 * a21), c11 = a00 * a22 - a02 * a20, c12 = -(a00 * a21 - a01 * a20);
        double c20 = a01 * a12 - a02 * a11, c21 = -(a00 * a12 - a02 * a10), c22 = a00 * a11 - a01 * a10;
        const Vec3 r = normalize(Vec3{Real(c00 * n.x + c01 * n.y + c02 * n.z),
                                      Real(c10 * n.x + c11 * n.y + c12 * n.z),
                                      Real(c20 * n.x + c21 * n.y + c22 * n.z)});
        return mirrors() ? -r : r;
    }
};

Mat4 nodeLocalMatrix(const Json& node) {
    Mat4 M{};
    if (const Json* mat = node.find("matrix"); mat && mat->isArray() && mat->items.size() == 16) {
        for (int i = 0; i < 16; ++i) M.m[i] = mat->items[i].number;
        return M;
    }
    double tx = 0, ty = 0, tz = 0;
    double qx = 0, qy = 0, qz = 0, qw = 1;
    double sx = 1, sy = 1, sz = 1;
    if (const Json* t = node.find("translation"); t && t->isArray() && t->items.size() == 3) {
        tx = t->items[0].number; ty = t->items[1].number; tz = t->items[2].number;
    }
    if (const Json* r = node.find("rotation"); r && r->isArray() && r->items.size() == 4) {
        qx = r->items[0].number; qy = r->items[1].number; qz = r->items[2].number; qw = r->items[3].number;
    }
    if (const Json* s = node.find("scale"); s && s->isArray() && s->items.size() == 3) {
        sx = s->items[0].number; sy = s->items[1].number; sz = s->items[2].number;
    }
    double xx = qx * qx, yy = qy * qy, zz = qz * qz;
    double xy = qx * qy, xz = qx * qz, yz = qy * qz;
    double wx = qw * qx, wy = qw * qy, wz = qw * qz;
    M.m[0] = (1 - 2 * (yy + zz)) * sx; M.m[1] = (2 * (xy + wz)) * sx;     M.m[2] = (2 * (xz - wy)) * sx;
    M.m[4] = (2 * (xy - wz)) * sy;     M.m[5] = (1 - 2 * (xx + zz)) * sy; M.m[6] = (2 * (yz + wx)) * sy;
    M.m[8] = (2 * (xz + wy)) * sz;     M.m[9] = (2 * (yz - wx)) * sz;     M.m[10] = (1 - 2 * (xx + yy)) * sz;
    M.m[12] = tx; M.m[13] = ty; M.m[14] = tz;
    return M;
}

/// File name in a glTF URI: "my%20mesh.bin" is "my mesh.bin". False for a malformed escape.
bool decodeUri(const std::string& uri, std::string& path) {
    path.clear();
    for (size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] != '%') { path.push_back(uri[i]); continue; }
        unsigned value = 0;
        for (int k = 0; k < 2; ++k) {
            const char c = ++i < uri.size() ? uri[i] : '\0';
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0) return false;
            value = value * 16 + unsigned(digit);
        }
        if (value == 0) return false;  // would cut the path short
        path.push_back(char(value));
    }
    return true;
}

/// JSON number as an array index, -1 when it is not one.
int gltfIndex(double v) { return v >= 0 && v <= 2147483647.0 ? int(v) : -1; }

int gltfTypeComponents(const std::string& t) {
    if (t == "SCALAR") return 1;
    if (t == "VEC2") return 2;
    if (t == "VEC3") return 3;
    if (t == "VEC4") return 4;
    return 0;
}

size_t gltfComponentBytes(int ct) {
    switch (ct) {
        case 5120: case 5121: return 1;
        case 5122: case 5123: return 2;
        case 5125: case 5126: return 4;
        default: return 0;
    }
}

double readGltfComponent(const uint8_t* p, int ct, bool normalized) {
    switch (ct) {
        case 5120: { int8_t v = static_cast<int8_t>(*p); return normalized ? std::max(double(v) / 127.0, -1.0) : double(v); }
        case 5121: { uint8_t v = *p; return normalized ? double(v) / 255.0 : double(v); }
        case 5122: { int16_t v; std::memcpy(&v, p, 2); return normalized ? std::max(double(v) / 32767.0, -1.0) : double(v); }
        case 5123: { uint16_t v; std::memcpy(&v, p, 2); return normalized ? double(v) / 65535.0 : double(v); }
        case 5125: { uint32_t v; std::memcpy(&v, p, 4); return double(v); }
        case 5126: { float v; std::memcpy(&v, p, 4); return double(v); }
        default: return 0.0;
    }
}

bool readAccessor(const Json& root, const std::vector<std::vector<uint8_t>>& buffers, int accIdx,
                  std::vector<double>& outVals, int& outComps, size_t& outCount) {
    const Json* accs = root.find("accessors");
    const Json* bvs = root.find("bufferViews");
    if (!accs || !bvs || accIdx < 0 || size_t(accIdx) >= accs->items.size()) return false;
    const Json& acc = accs->items[accIdx];
    int bvIdx = gltfIndex(acc.getNumber("bufferView", -1));
    if (bvIdx < 0 || size_t(bvIdx) >= bvs->items.size()) return false;
    const Json& bv = bvs->items[bvIdx];
    int bufIdx = gltfIndex(bv.getNumber("buffer", 0));
    if (bufIdx < 0 || size_t(bufIdx) >= buffers.size()) return false;

    const std::string empty;
    int comps = gltfTypeComponents(acc.getString("type", empty));
    int ct = gltfIndex(acc.getNumber("componentType", 0));
    size_t compBytes = gltfComponentBytes(ct);
    if (comps == 0 || compBytes == 0) return false;

    const auto& buf = buffers[bufIdx];
    const size_t elemBytes = size_t(comps) * compBytes;
    const double fields[4] = {acc.getNumber("count", 0), bv.getNumber("byteOffset", 0),
                              acc.getNumber("byteOffset", 0), bv.getNumber("byteStride", 0)};
    for (double f : fields) {
        if (!(f >= 0 && f <= double(buf.size()))) return false;  // so that nothing below can overflow
    }
    const size_t count = size_t(fields[0]), base = size_t(fields[1]) + size_t(fields[2]);
    const size_t stride = fields[3] > 0 ? size_t(fields[3]) : elemBytes;
    const bool norm = acc.getBool("normalized", false);
    if (count > 0) {
        if (base + elemBytes > buf.size()) return false;
        if (stride == 0 || (count - 1) > (buf.size() - base - elemBytes) / stride) return false;
    }

    outVals.resize(count * size_t(comps));
    outComps = comps;
    outCount = count;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* elem = buf.data() + base + i * stride;
        for (int c = 0; c < comps; ++c) {
            outVals[i * size_t(comps) + c] = readGltfComponent(elem + c * compBytes, ct, norm);
        }
    }
    return true;
}

/// Calls `fn(object)` for every object at any depth, except in `extras`, which belong to the application.
template <class J, class Fn>
void forEachObject(J& j, const Fn& fn) {
    for (auto& i : j.items) forEachObject(i, fn);
    if (!j.members.empty()) fn(j);
    for (auto& [name, value] : j.members) {
        if (name != "extras") forEachObject(value, fn);
    }
}

/// Removes the textures for which `drop(reference)` holds, and the factors they masked: those of a glow, a coat or
/// glass are at full strength beside a texture. Factors that tint or dim, and those that are not "nothing" by default, stay.
template <class Fn>
void dropTextures(Json& materials, const Fn& drop) {
    forEachObject(materials, [&](Json& j) {
        std::vector<std::string> stems;
        std::erase_if(j.members, [&](const auto& m) {
            const std::string& name = m.first;
            if (name.size() < 7 || name.compare(name.size() - 7, 7, "Texture") != 0 || !m.second.isObject() || !drop(m.second)) return false;
            stems.push_back(name.substr(0, name.size() - 7));
            return true;
        });
        for (const std::string& stem : stems) {
            if (stem == "metallicRoughness") j.set("metallicFactor", Json::number_(0));  // all metal by default
            if (stem == "specularGlossiness") {  // a mirror by default
                Json plain = Json::array();
                for (int k = 0; k < 3; ++k) plain.push(Json::number_(0.04));
                j.set("specularFactor", std::move(plain));
                j.set("glossinessFactor", Json::number_(0));
            }
            for (const char* off : {"emissive", "clearcoat", "sheenColor", "transmission", "diffuseTransmission", "thickness", "iridescence"}) {
                if (stem == off) std::erase_if(j.members, [&](const auto& m) { return m.first == stem + "Factor"; });
            }
        }
    });
}

/// The set of texture coordinates that a reference to a texture uses.
double textureSet(const Json& reference) {
    const Json* extensions = reference.find("extensions");
    const Json* transform = extensions ? extensions->find("KHR_texture_transform") : nullptr;
    const double set = reference.getNumber("texCoord", 0);
    return transform ? transform->getNumber("texCoord", set) : set;
}

/// Takes over materials, textures, samplers and the bytes of all images.
std::shared_ptr<GltfAppearance> readAppearance(const Json& root, const std::vector<std::vector<uint8_t>>& buffers, const std::string& dir, MeshLoadInfo& info) {
    const Json* materials = root.find("materials");
    if (!materials || !materials->isArray() || materials->items.empty()) return nullptr;
    auto look = std::make_shared<GltfAppearance>();
    look->materials = *materials;
    if (const Json* required = root.find("extensionsRequired")) {
        for (const Json& name : required->items) look->requiredExtensions.push_back(name.text);
    }
    auto copy = [&](const char* name, Json& to) {
        const Json* from = root.find(name);
        to = from && from->isArray() ? *from : Json::array();
    };
    copy("textures", look->textures);
    copy("samplers", look->samplers);
    Json images;
    copy("images", images);
    const Json* views = root.find("bufferViews");
    // Equal images are kept once, and all together cannot be larger than the buffers they come from: a small file must
    // not grow without limit by naming the same data again and again.
    using Bytes = std::shared_ptr<const std::vector<uint8_t>>;
    auto less = [](const Bytes& a, const Bytes& b) {
        return a->size() != b->size() ? a->size() < b->size() : std::memcmp(a->data(), b->data(), a->size()) < 0;
    };
    std::set<Bytes, decltype(less)> known(less);
    size_t left = 0;
    for (const auto& b : buffers) left += b.size();
    for (const Json& image : images.items) {
        std::vector<uint8_t> bytes;
        bool embedded = false;
        GltfAppearance::Image taken;
        taken.properties = Json::object();
        for (const auto& [name, value] : image.members) {
            if (name != "bufferView" && name != "uri" && name != "mimeType") taken.properties.set(name, value);
        }
        const std::string none, uri = image.getString("uri", none);
        std::string error, path;
        if (const Json* view = image.find("bufferView"); view && view->isNumber() && views && views->isArray()) {
            const int at = gltfIndex(view->number);
            if (at >= 0 && size_t(at) < views->items.size()) {
                const Json& v = views->items[size_t(at)];
                const int buffer = gltfIndex(v.getNumber("buffer", -1));
                const double offset = v.getNumber("byteOffset", 0), length = v.getNumber("byteLength", 0);
                if (buffer >= 0 && size_t(buffer) < buffers.size() && offset >= 0 && length > 0 && offset + length <= double(buffers[size_t(buffer)].size())) {
                    const uint8_t* data = buffers[size_t(buffer)].data() + size_t(offset);
                    bytes.assign(data, data + size_t(length));
                    embedded = true;
                }
            }
        } else if (uri.rfind("data:", 0) == 0) {
            const size_t comma = uri.find(',');
            if (comma == std::string::npos || !base64Decode(uri.substr(comma + 1), bytes)) bytes.clear();
        } else if (!uri.empty() && decodeUri(uri, path)) {
            if (!readFile(dir + path, bytes, error)) bytes.clear();
        }
        // Only real images go into the result: a file must not be able to fetch others from the disk with this.
        if (imageMimeType(bytes)) {
            const size_t size = bytes.size();
            auto shared = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
            const auto at = known.find(shared);
            if (at != known.end()) {
                taken.bytes = *at;
            } else if (!embedded || size <= left) {
                if (embedded) left -= size;
                taken.bytes = *known.insert(std::move(shared)).first;
            }
        }
        if (!taken.bytes) {
            info.warnings.push_back("image " + std::to_string(look->images.size()) + (uri.empty() || uri.rfind("data:", 0) == 0 ? "" : " (" + uri + ")") +
                                    " could not be read and is left out");
        }
        look->images.push_back(std::move(taken));
    }
    // Extensions with shared data at the top of the document are lost with it.
    if (const Json* shared = root.find("extensions")) {
        std::vector<Json*> parts{&look->materials, &look->textures, &look->samplers};
        for (GltfAppearance::Image& image : look->images) parts.push_back(&image.properties);
        for (Json* part : parts) {
            forEachObject(*part, [&](Json& j) {
                for (auto& m : j.members) {
                    if (m.first == "extensions") std::erase_if(m.second.members, [&](const auto& e) { return shared->find(e.first) != nullptr; });
                }
            });
        }
    }
    // A texture without any readable image is no texture; one of several sources can be enough.
    auto unreadable = [&](const auto& m) {
        const int at = m.first == "source" ? gltfIndex(m.second.isNumber() ? m.second.number : -1) : 0;
        return m.first == "source" && (at < 0 || size_t(at) >= look->images.size() || !look->images[size_t(at)].bytes);
    };
    std::vector<uint8_t> shown;
    for (Json& texture : look->textures.items) {
        std::erase_if(texture.members, unreadable);
        bool any = texture.find("source") != nullptr;
        for (auto& m : texture.members) {
            if (m.first != "extensions") continue;
            std::erase_if(m.second.members, [&](const auto& e) { return std::any_of(e.second.members.begin(), e.second.members.end(), unreadable); });
            for (const auto& e : m.second.members) any = any || e.second.find("source");
        }
        shown.push_back(any);
    }
    bool furtherSets = false;
    dropTextures(look->materials, [&](const Json& reference) {
        const int at = gltfIndex(reference.getNumber("index", -1));
        if (at < 0 || size_t(at) >= shown.size() || !shown[size_t(at)]) return true;
        furtherSets = furtherSets || textureSet(reference) > 1;
        return textureSet(reference) > 1;
    });
    if (furtherSets) info.warnings.push_back("textures that use a third set of texture coordinates are left out");
    return look;
}

bool loadGltfCommon(const Json& root, std::vector<uint8_t>* glbBin, const std::string& pathHint,
                    const MeshLoadOptions& opts, Mesh& out, MeshLoadInfo& info, std::string& error) {
    out.clear();
    info.materials.clear();

    // Load buffers (GLB chunk 1, data: URIs, or external files relative to pathHint).
    std::string dir;
    auto slash = pathHint.find_last_of("/\\");
    if (slash != std::string::npos) dir = pathHint.substr(0, slash + 1);

    std::vector<std::vector<uint8_t>> buffers;
    if (const Json* bufs = root.find("buffers"); bufs && bufs->isArray()) {
        for (size_t i = 0; i < bufs->items.size(); ++i) {
            const Json& b = bufs->items[i];
            std::string empty;
            const std::string& uri = b.getString("uri", empty);
            std::vector<uint8_t> bytes;
            if (uri.empty() && i == 0 && glbBin) {
                bytes = std::move(*glbBin);
            } else if (uri.rfind("data:", 0) == 0) {
                auto comma = uri.find(',');
                if (comma == std::string::npos || !base64Decode(uri.substr(comma + 1), bytes)) {
                    error = "invalid base64 buffer URI in glTF";
                    return false;
                }
            } else if (!uri.empty()) {
                std::string fErr, name;
                if (!decodeUri(uri, name)) {
                    error = "malformed glTF buffer name: " + uri;
                    return false;
                }
                if (!readFile(dir + name, bytes, fErr)) {
                    error = "failed loading glTF buffer '" + uri + "': " + fErr;
                    return false;
                }
            }
            buffers.push_back(std::move(bytes));
        }
    } else if (glbBin) {
        buffers.push_back(std::move(*glbBin));
    }

    if (const Json* mats = root.find("materials"); mats && mats->isArray()) {
        std::string empty;
        for (size_t i = 0; i < mats->items.size(); ++i) {
            info.materials.push_back(mats->items[i].getString("name", empty));
        }
    }
    info.appearance = readAppearance(root, buffers, dir, info);
    // Primitives without a material have the plain one of the format, not the first of the file.
    Index plainMaterial = kInvalidIndex;

    const Json* meshes = root.find("meshes");
    if (!meshes || !meshes->isArray()) {
        error = "glTF contains no meshes";
        return false;
    }

    auto appendMeshInstance = [&](int meshIdx, const Mat4& world) -> bool {
        if (meshIdx < 0 || size_t(meshIdx) >= meshes->items.size()) return true;
        const Json* prims = meshes->items[meshIdx].find("primitives");
        if (!prims || !prims->isArray()) return true;

        for (size_t pi = 0; pi < prims->items.size(); ++pi) {
            const Json& prim = prims->items[pi];
            int mode = gltfIndex(prim.getNumber("mode", 4));
            if (mode != 4) continue;  // TRIANGLES only
            const Json* attrs = prim.find("attributes");
            if (!attrs || !attrs->isObject()) continue;
            const Json* posAcc = attrs->find("POSITION");
            if (!posAcc || !posAcc->isNumber()) continue;

            std::vector<double> posVals;
            int posC = 0;
            size_t vCount = 0;
            if (!readAccessor(root, buffers, gltfIndex(posAcc->number), posVals, posC, vCount) || posC != 3) {
                error = "invalid glTF POSITION accessor";
                return false;
            }

            std::vector<double> normVals, uvVals, uv1Vals, colVals;
            int normC = 0, uvC = 0, uv1C = 0, colC = 0;
            size_t normN = 0, uvN = 0, uv1N = 0, colN = 0;
            bool hasN = false, hasUv = false, hasUv1 = false, hasCol = false;
            if (const Json* a = attrs->find("NORMAL"); a && a->isNumber())
                hasN = readAccessor(root, buffers, gltfIndex(a->number), normVals, normC, normN) && normC == 3 && normN == vCount;
            if (const Json* a = attrs->find("TEXCOORD_0"); a && a->isNumber())
                hasUv = readAccessor(root, buffers, gltfIndex(a->number), uvVals, uvC, uvN) && uvC == 2 && uvN == vCount;
            if (const Json* a = attrs->find("TEXCOORD_1"); a && a->isNumber())
                hasUv1 = readAccessor(root, buffers, gltfIndex(a->number), uv1Vals, uv1C, uv1N) && uv1C == 2 && uv1N == vCount;
            if (const Json* a = attrs->find("COLOR_0"); a && a->isNumber())
                hasCol = readAccessor(root, buffers, gltfIndex(a->number), colVals, colC, colN) && (colC == 3 || colC == 4) && colN == vCount;

            std::vector<Index> idxList;
            if (const Json* idxAcc = prim.find("indices"); idxAcc && idxAcc->isNumber()) {
                std::vector<double> iv;
                int ic = 0;
                size_t in = 0;
                if (!readAccessor(root, buffers, gltfIndex(idxAcc->number), iv, ic, in) || ic != 1) {
                    error = "invalid glTF indices accessor";
                    return false;
                }
                idxList.resize(in);
                for (size_t i = 0; i < in; ++i) idxList[i] = indexFromNumber(iv[i]);
            } else {
                idxList.resize(vCount);
                for (size_t i = 0; i < vCount; ++i) idxList[i] = Index(i);
            }

            Mesh sub;
            sub.positions.resize(vCount);
            for (size_t i = 0; i < vCount; ++i) {
                Vec3 p{Real(posVals[i * 3]), Real(posVals[i * 3 + 1]), Real(posVals[i * 3 + 2])};
                sub.positions[i] = world.transformPoint(p);
            }
            const Index triCount = Index(idxList.size() / 3);
            const int matId = gltfIndex(prim.getNumber("material", -1));
            Index useMat = 0;
            if (opts.splitPrimitivesByMaterial && info.appearance) {
                if (matId >= 0 && size_t(matId) < info.appearance->materials.items.size()) {
                    useMat = Index(matId);
                } else {
                    if (plainMaterial == kInvalidIndex) {
                        plainMaterial = Index(info.materials.size());
                        info.materials.push_back("default");
                    }
                    useMat = plainMaterial;
                }
            }

            // The format defines front faces of a mirrored node as clockwise.
            const bool mirrored = world.mirrors();
            sub.indices.reserve(size_t(triCount) * 3);
            for (Index t = 0; t < triCount; ++t) {
                Index i0 = idxList[t * 3], i1 = idxList[t * 3 + 1], i2 = idxList[t * 3 + 2];
                if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
                if (mirrored) std::swap(i1, i2);
                sub.indices.push_back(i0);
                sub.indices.push_back(i1);
                sub.indices.push_back(i2);
            }
            const Index keptTris = sub.triangleCount();
            if (opts.splitPrimitivesByMaterial && !info.materials.empty()) {
                sub.materials.assign(keptTris, useMat);
            }
            if (hasN) {
                int ni = sub.requireAttribute(attr::kNormal, 3);
                for (Index c = 0; c < keptTris * 3; ++c) {
                    Index v = sub.indices[c];
                    Vec3 n = world.transformNormal({Real(normVals[v * 3]), Real(normVals[v * 3 + 1]), Real(normVals[v * 3 + 2])});
                    Real* dst = sub.corner[ni].at(c / 3, c % 3);
                    dst[0] = n.x; dst[1] = n.y; dst[2] = n.z;
                }
            }
            auto takeUvs = [&](const char* name, const std::vector<double>& values) {
                const int ui = sub.requireAttribute(name, 2);
                for (Index c = 0; c < keptTris * 3; ++c) {
                    const Index v = sub.indices[c];
                    Real* dst = sub.corner[ui].at(c / 3, c % 3);
                    dst[0] = Real(values[v * 2]);
                    dst[1] = Real(values[v * 2 + 1]);
                }
            };
            if (hasUv) takeUvs(attr::kUv, uvVals);
            if (hasUv1) takeUvs(attr::kUv1, uv1Vals);
            if (hasCol) {
                int ci = sub.requireAttribute(attr::kColor, 4);
                for (Index c = 0; c < keptTris * 3; ++c) {
                    Index v = sub.indices[c];
                    Real* dst = sub.corner[ci].at(c / 3, c % 3);
                    dst[0] = Real(colVals[v * colC]);
                    dst[1] = Real(colVals[v * colC + 1]);
                    dst[2] = Real(colVals[v * colC + 2]);
                    dst[3] = (colC == 4) ? Real(colVals[v * colC + 3]) : Real(1);
                }
            }
            // Primitives may share vertices with others: only those this one uses, in their order.
            std::vector<Index> renumber(vCount, kInvalidIndex);
            for (Index v : sub.indices) renumber[v] = 0;
            Index used = 0;
            for (Index& r : renumber) {
                if (r == 0) r = used++;
            }
            if (used < vCount) {
                for (Index v = 0; v < vCount; ++v) {
                    if (renumber[v] != kInvalidIndex) sub.positions[renumber[v]] = sub.positions[v];
                }
                sub.positions.resize(used);
                for (Index& v : sub.indices) v = renumber[v];
            }
            if (!appendPart(out, sub)) {
                error = "incompatible attribute dimensions across glTF primitives";
                return false;
            }
        }
        return true;
    };

    const Json* nodes = root.find("nodes");
    if (nodes && nodes->isArray() && !nodes->items.empty()) {
        std::vector<uint8_t> hasParent(nodes->items.size(), 0);
        for (const Json& n : nodes->items) {
            if (const Json* ch = n.find("children"); ch && ch->isArray()) {
                for (const Json& c : ch->items) {
                    int ci = gltfIndex(c.number);
                    if (ci < 0 || size_t(ci) >= hasParent.size()) continue;
                    // The format requires strict trees. Enforcing it also rules out cycles below a
                    // root and nodes whose instances would double at every level.
                    if (hasParent[ci]) { error = "glTF node has more than one parent"; return false; }
                    hasParent[ci] = 1;
                }
            }
        }
        std::function<bool(int, const Mat4&, int)> walk = [&](int idx, const Mat4& parent, int depth) -> bool {
            if (idx < 0 || size_t(idx) >= nodes->items.size()) return true;
            if (depth > 1000) { error = "glTF node hierarchy too deep"; return false; }
            const Json& n = nodes->items[idx];
            Mat4 world = Mat4::mul(parent, nodeLocalMatrix(n));
            if (const Json* m = n.find("mesh"); m && m->isNumber()) {
                if (!appendMeshInstance(gltfIndex(m->number), world)) return false;
            }
            if (const Json* ch = n.find("children"); ch && ch->isArray()) {
                for (const Json& c : ch->items) {
                    if (!walk(gltfIndex(c.number), world, depth + 1)) return false;
                }
            }
            return true;
        };
        for (size_t i = 0; i < nodes->items.size(); ++i) {
            if (!hasParent[i]) {
                if (!walk(int(i), Mat4{}, 0)) return false;
            }
        }
    } else {
        for (size_t i = 0; i < meshes->items.size(); ++i) {
            if (!appendMeshInstance(int(i), Mat4{})) return false;
        }
    }

    return true;
}

bool loadGlb(const uint8_t* data, size_t size, const MeshLoadOptions& opts, Mesh& out, MeshLoadInfo& info,
             std::string& error) {
    if (size < 20 || std::memcmp(data, "glTF", 4) != 0) {
        error = "invalid GLB header";
        return false;
    }
    auto rd32 = [](const uint8_t* p) {
        return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
    };
    uint32_t version = rd32(data + 4);
    uint32_t totalLen = rd32(data + 8);
    if (version != 2 || totalLen > size) {
        error = "unsupported GLB version or truncated file";
        return false;
    }

    size_t pos = 12;
    const char* jsonPtr = nullptr;
    size_t jsonLen = 0;
    std::vector<uint8_t> bin;
    while (pos + 8 <= totalLen) {
        uint32_t cLen = rd32(data + pos);
        uint32_t cType = rd32(data + pos + 4);
        pos += 8;
        if (pos + cLen > totalLen) { error = "truncated GLB chunk"; return false; }
        if (cType == 0x4E4F534Au) {  // "JSON"
            jsonPtr = reinterpret_cast<const char*>(data + pos);
            jsonLen = cLen;
        } else if (cType == 0x004E4942u) {  // "BIN\0"
            bin.assign(data + pos, data + pos + cLen);
        }
        pos += cLen;
    }
    if (!jsonPtr) { error = "GLB missing JSON chunk"; return false; }
    Json root;
    if (!parseJson(jsonPtr, jsonLen, root, error)) return false;
    return loadGltfCommon(root, &bin, opts.pathHint, opts, out, info, error);
}

bool saveGltfOrGlb(const Mesh& mesh, const MeshSaveOptions& options, bool asGlb, std::vector<uint8_t>& out,
                   std::string& error) {
    Mesh packed = mesh;
    if (!options.writeNormals) packed.removeAttribute(attr::kNormal);
    if (!options.writeUvs) {
        packed.removeAttribute(attr::kUv);
        packed.removeAttribute(attr::kUv1);
    }
    int ni = packed.findAttribute(attr::kNormal);
    int ui = packed.findAttribute(attr::kUv);
    int u1 = packed.findAttribute(attr::kUv1);
    int ci = packed.findAttribute(attr::kColor);
    if (ni >= 0 || ui >= 0 || u1 >= 0 || ci >= 0) splitVertexSeams(packed);

    const Index vCount = packed.vertexCount();
    const Index tCount = packed.triangleCount();

    std::vector<float> posBuf(size_t(vCount) * 3, 0.0f);
    Vec3 pMin{std::numeric_limits<Real>::infinity(), std::numeric_limits<Real>::infinity(),
              std::numeric_limits<Real>::infinity()};
    Vec3 pMax{-std::numeric_limits<Real>::infinity(), -std::numeric_limits<Real>::infinity(),
              -std::numeric_limits<Real>::infinity()};
    for (Index i = 0; i < vCount; ++i) {
        const Vec3& p = packed.positions[i];
        posBuf[i * 3] = p.x; posBuf[i * 3 + 1] = p.y; posBuf[i * 3 + 2] = p.z;
        pMin.x = std::min(pMin.x, p.x); pMin.y = std::min(pMin.y, p.y); pMin.z = std::min(pMin.z, p.z);
        pMax.x = std::max(pMax.x, p.x); pMax.y = std::max(pMax.y, p.y); pMax.z = std::max(pMax.z, p.z);
    }

    std::vector<float> normBuf, uvBuf, uv1Buf, colBuf;
    if (ni >= 0 && packed.corner[ni].dim == 3) {
        normBuf.assign(size_t(vCount) * 3, 0.0f);
        for (Index c = 0; c < tCount * 3; ++c) {
            Index v = packed.indices[c];
            const Real* p = packed.corner[ni].at(c / 3, c % 3);
            normBuf[v * 3] = p[0]; normBuf[v * 3 + 1] = p[1]; normBuf[v * 3 + 2] = p[2];
        }
    }
    auto gatherUvs = [&](int at, std::vector<float>& to) {
        if (at < 0 || packed.corner[at].dim != 2) return;
        to.assign(size_t(vCount) * 2, 0.0f);
        for (Index c = 0; c < tCount * 3; ++c) std::copy_n(packed.corner[at].at(c / 3, c % 3), 2, &to[size_t(packed.indices[c]) * 2]);
    };
    gatherUvs(ui, uvBuf);
    gatherUvs(u1, uv1Buf);
    if (ci >= 0 && packed.corner[ci].dim == 4) {
        colBuf.assign(size_t(vCount) * 4, 1.0f);
        for (Index c = 0; c < tCount * 3; ++c) {
            Index v = packed.indices[c];
            const Real* p = packed.corner[ci].at(c / 3, c % 3);
            colBuf[v * 4] = p[0]; colBuf[v * 4 + 1] = p[1]; colBuf[v * 4 + 2] = p[2]; colBuf[v * 4 + 3] = p[3];
        }
    }

    std::vector<uint8_t> bin;
    Json bufferViews = Json::array();
    Json accessors = Json::array();

    auto appendView = [&](const void* ptr, size_t bytes, int target) -> int {
        while (bin.size() % 4 != 0) bin.push_back(0);
        size_t offset = bin.size();
        const auto* b = static_cast<const uint8_t*>(ptr);
        bin.insert(bin.end(), b, b + bytes);
        Json bv = Json::object();
        bv.set("buffer", Json::number_(0));
        bv.set("byteOffset", Json::number_(double(offset)));
        bv.set("byteLength", Json::number_(double(bytes)));
        if (target != 0) bv.set("target", Json::number_(target));
        int idx = int(bufferViews.items.size());
        bufferViews.push(std::move(bv));
        return idx;
    };

    auto appendAcc = [&](int bv, int compType, size_t count, const char* type) -> int {
        Json a = Json::object();
        a.set("bufferView", Json::number_(bv));
        a.set("componentType", Json::number_(compType));
        a.set("count", Json::number_(double(count)));
        a.set("type", Json::string(type));
        int idx = int(accessors.items.size());
        accessors.push(std::move(a));
        return idx;
    };

    int posBv = appendView(posBuf.data(), posBuf.size() * sizeof(float), 34962);
    int posAcc = appendAcc(posBv, 5126, vCount, "VEC3");
    if (vCount > 0) {
        Json mn = Json::array(); mn.push(Json::number_(pMin.x)); mn.push(Json::number_(pMin.y)); mn.push(Json::number_(pMin.z));
        Json mx = Json::array(); mx.push(Json::number_(pMax.x)); mx.push(Json::number_(pMax.y)); mx.push(Json::number_(pMax.z));
        accessors.items[posAcc].set("min", std::move(mn));
        accessors.items[posAcc].set("max", std::move(mx));
    }

    Json primAttrs = Json::object();
    primAttrs.set("POSITION", Json::number_(posAcc));
    if (!normBuf.empty()) {
        int bv = appendView(normBuf.data(), normBuf.size() * sizeof(float), 34962);
        primAttrs.set("NORMAL", Json::number_(appendAcc(bv, 5126, vCount, "VEC3")));
    }
    if (!uvBuf.empty()) {
        int bv = appendView(uvBuf.data(), uvBuf.size() * sizeof(float), 34962);
        primAttrs.set("TEXCOORD_0", Json::number_(appendAcc(bv, 5126, vCount, "VEC2")));
    }
    if (!uvBuf.empty() && !uv1Buf.empty()) {  // the format wants them numbered without gaps
        int bv = appendView(uv1Buf.data(), uv1Buf.size() * sizeof(float), 34962);
        primAttrs.set("TEXCOORD_1", Json::number_(appendAcc(bv, 5126, vCount, "VEC2")));
    }
    if (!colBuf.empty()) {
        int bv = appendView(colBuf.data(), colBuf.size() * sizeof(float), 34962);
        primAttrs.set("COLOR_0", Json::number_(appendAcc(bv, 5126, vCount, "VEC4")));
    }

    // Group triangles by material id so multi-material meshes round-trip cleanly.
    std::map<Index, std::vector<uint32_t>> matGroups;
    const bool hasMats = packed.materials.size() == tCount;
    for (Index t = 0; t < tCount; ++t) {
        Index m = hasMats ? packed.materials[t] : 0;
        auto& g = matGroups[m];
        g.push_back(packed.indices[t * 3]);
        g.push_back(packed.indices[t * 3 + 1]);
        g.push_back(packed.indices[t * 3 + 2]);
    }
    if (matGroups.empty()) matGroups[0] = {};

    Json prims = Json::array();
    GltfAppearance look;
    if (options.appearance) {
        look = *options.appearance;
        if (uvBuf.empty()) look.removeTextures();
        else if (uv1Buf.empty()) dropTextures(look.materials, [](const Json& reference) { return textureSet(reference) == 1; });
    }
    Json mats = look.empty() ? Json::array() : look.materials;
    for (const auto& [matId, idxVec] : matGroups) {
        int ibv = appendView(idxVec.data(), idxVec.size() * sizeof(uint32_t), 34963);
        int iacc = appendAcc(ibv, 5125, idxVec.size(), "SCALAR");
        Json prim = Json::object();
        prim.set("attributes", primAttrs);
        prim.set("indices", Json::number_(iacc));
        if (hasMats || !options.materials.empty()) {
            while (mats.items.size() <= matId) {
                Json m = Json::object();
                size_t mi = mats.items.size();
                std::string mname = (mi < options.materials.size() && !options.materials[mi].empty())
                                        ? options.materials[mi]
                                        : ("material_" + std::to_string(mi));
                m.set("name", Json::string(mname));
                mats.push(std::move(m));
            }
            prim.set("material", Json::number_(double(matId)));
        }
        prims.push(std::move(prim));
    }
    Json images = Json::array();
    std::map<const std::vector<uint8_t>*, int> written;
    std::vector<uint8_t> pixel;  // in place of unreadable images, as textures refer to images by number
    for (const GltfAppearance::Image& image : look.images) {
        Json j = image.properties.isObject() ? image.properties : Json::object();
        if (!image.bytes && pixel.empty() && !saveImage(Image(1, 1, 3), ImageFormat::PNG, {}, pixel, &error)) return false;
        const std::vector<uint8_t>& bytes = image.bytes ? *image.bytes : pixel;
        const char* type = imageMimeType(bytes);
        if (!type) {
            error = "an image of the materials is in no known format";
            return false;
        }
        auto [at, fresh] = written.emplace(&bytes, 0);
        if (fresh) at->second = appendView(bytes.data(), bytes.size(), 0);
        j.set("mimeType", Json::string(type));
        j.set("bufferView", Json::number_(at->second));
        images.push(std::move(j));
    }
    while (bin.size() % 4 != 0) bin.push_back(0);

    Json root = Json::object();
    Json asset = Json::object();
    asset.set("version", Json::string("2.0"));
    asset.set("generator", Json::string(std::string("optima ") + versionString()));
    root.set("asset", std::move(asset));
    root.set("scene", Json::number_(0));

    Json scene0 = Json::object();
    Json sceneNodes = Json::array();
    sceneNodes.push(Json::number_(0));
    scene0.set("nodes", std::move(sceneNodes));
    Json scenes = Json::array();
    scenes.push(std::move(scene0));
    root.set("scenes", std::move(scenes));

    Json node0 = Json::object();
    node0.set("name", Json::string(options.name.empty() ? "mesh" : options.name));
    node0.set("mesh", Json::number_(0));
    Json nodes = Json::array();
    nodes.push(std::move(node0));
    root.set("nodes", std::move(nodes));

    Json mesh0 = Json::object();
    mesh0.set("name", Json::string(options.name.empty() ? "mesh" : options.name));
    mesh0.set("primitives", std::move(prims));
    Json meshes = Json::array();
    meshes.push(std::move(mesh0));
    root.set("meshes", std::move(meshes));

    // Extensions have to be declared, also those that came along inside materials and textures.
    std::set<std::string> extensions;
    for (const Json* part : {&mats, &look.textures, &look.samplers, &images}) {
        forEachObject(*part, [&](const Json& j) {
            if (const Json* here = j.find("extensions")) for (const auto& e : here->members) extensions.insert(e.first);
        });
    }
    Json used = Json::array(), required = Json::array();
    for (const std::string& name : extensions) {
        used.push(Json::string(name));
        if (std::find(look.requiredExtensions.begin(), look.requiredExtensions.end(), name) != look.requiredExtensions.end()) required.push(Json::string(name));
    }
    if (!used.items.empty()) root.set("extensionsUsed", std::move(used));
    if (!required.items.empty()) root.set("extensionsRequired", std::move(required));
    if (!mats.items.empty()) root.set("materials", std::move(mats));
    if (!look.textures.items.empty()) root.set("textures", std::move(look.textures));
    if (!look.samplers.items.empty()) root.set("samplers", std::move(look.samplers));
    if (!images.items.empty()) root.set("images", std::move(images));

    Json buf0 = Json::object();
    buf0.set("byteLength", Json::number_(double(bin.size())));
    if (!asGlb) {
        buf0.set("uri", Json::string("data:application/octet-stream;base64," + base64Encode(bin.data(), bin.size())));
    }
    Json buffers = Json::array();
    buffers.push(std::move(buf0));
    root.set("buffers", std::move(buffers));
    root.set("bufferViews", std::move(bufferViews));
    root.set("accessors", std::move(accessors));

    if (!asGlb) {
        std::string text = root.dump(2);
        out.assign(text.begin(), text.end());
        return true;
    }

    std::string jsonText = root.dump(0);
    while (jsonText.size() % 4 != 0) jsonText.push_back(' ');

    if (28 + uint64_t(jsonText.size()) + bin.size() > 0xFFFFFFFFu) {
        error = "more than 4 GB do not fit into a .glb file";
        return false;
    }
    uint32_t totalLen = uint32_t(12 + 8 + jsonText.size() + 8 + bin.size());
    out.clear();
    out.reserve(totalLen);
    auto put32 = [&](uint32_t v) {
        out.push_back(uint8_t(v)); out.push_back(uint8_t(v >> 8));
        out.push_back(uint8_t(v >> 16)); out.push_back(uint8_t(v >> 24));
    };
    out.insert(out.end(), {'g', 'l', 'T', 'F'});
    put32(2);
    put32(totalLen);
    put32(uint32_t(jsonText.size()));
    put32(0x4E4F534Au);  // JSON
    out.insert(out.end(), jsonText.begin(), jsonText.end());
    put32(uint32_t(bin.size()));
    put32(0x004E4942u);  // BIN
    out.insert(out.end(), bin.begin(), bin.end());
    return true;
}

}  // namespace

// ---------------------------------------------------------------- Public mesh load / save

namespace {

bool decodeMesh(MeshFormat fmt, const uint8_t* data, size_t size, const MeshLoadOptions& options, Mesh& out,
                MeshLoadInfo& info, std::string& error) {
    switch (fmt) {
        case MeshFormat::Obj: return loadObj(data, size, out, info, error);
        case MeshFormat::Ply: return loadPly(data, size, out, error);
        case MeshFormat::Stl: return loadStl(data, size, out);
        case MeshFormat::Glb: return loadGlb(data, size, options, out, info, error);
        case MeshFormat::Fbx: return loadFbx(data, size, options.pathHint, out, info, error);
        case MeshFormat::Gltf: {
            Json root;
            if (!parseJson(reinterpret_cast<const char*>(data), size, root, error)) return false;
            return loadGltfCommon(root, nullptr, options.pathHint, options, out, info, error);
        }
        default:
            error = "unknown mesh format";
            return false;
    }
}

}  // namespace

void GltfAppearance::append(const GltfAppearance& other) {
    const double textureBase = double(textures.items.size()), samplerBase = double(samplers.items.size()), imageBase = double(images.size());
    auto shift = [](Json& j, const char* name, double by) {
        for (auto& [key, value] : j.members) if (key == name && value.isNumber()) value.number += by;
    };
    for (Json material : other.materials.items) {
        forEachObject(material, [&](Json& j) {
            for (auto& [name, value] : j.members) {
                if (name.size() >= 7 && name.compare(name.size() - 7, 7, "Texture") == 0 && value.isObject()) shift(value, "index", textureBase);
            }
        });
        materials.push(std::move(material));
    }
    for (Json texture : other.textures.items) {
        shift(texture, "source", imageBase);
        shift(texture, "sampler", samplerBase);
        for (auto& [key, extensions] : texture.members) {
            if (key == "extensions") for (auto& entry : extensions.members) shift(entry.second, "source", imageBase);  // other image formats
        }
        textures.push(std::move(texture));
    }
    for (const Json& sampler : other.samplers.items) samplers.push(sampler);
    for (Image image : other.images) {  // equal images of different files are kept once, as within one
        for (const Image& have : images) {
            if (image.bytes && have.bytes && *have.bytes == *image.bytes) { image.bytes = have.bytes; break; }
        }
        images.push_back(std::move(image));
    }
    requiredExtensions.insert(requiredExtensions.end(), other.requiredExtensions.begin(), other.requiredExtensions.end());  // looked up by name
}

bool appendModel(Mesh& to, MeshLoadInfo& toInfo, const Mesh& from, const MeshLoadInfo& fromInfo) {
    // How many materials each side has: named, in the document, or used.
    auto countOf = [](const Mesh& m, const MeshLoadInfo& info) {
        size_t n = std::max(info.materials.size(), info.appearance ? info.appearance->materials.items.size() : 0);
        for (uint32_t id : m.materials) n = std::max(n, size_t(id) + 1);
        return std::max<size_t>(n, m.empty() ? 0 : 1);
    };
    const size_t before = countOf(to, toInfo), added = countOf(from, fromInfo);
    // What one side lacks: computed normals and white colours (appendPart), not zeros.
    const bool toHasUvs = to.findAttribute(attr::kUv) >= 0;
    Mesh other = from;
    for (Mesh* side : {&to, &other}) {
        const Mesh& opposite = side == &to ? from : to;
        if (!side->empty() && opposite.findAttribute(attr::kNormal) >= 0 && side->findAttribute(attr::kNormal) < 0) computeNormals(*side);
    }
    if (other.materials.size() != other.triangleCount()) other.materials.assign(other.triangleCount(), 0);
    for (uint32_t& id : other.materials) id += uint32_t(before);
    if (!appendPart(to, other)) return false;

    // Names and documents of both, one entry for every material.
    auto plain = [](const MeshLoadInfo& info, size_t first, size_t count) {
        GltfAppearance look;
        look.materials = Json::array();
        look.textures = look.samplers = Json::array();
        for (size_t i = first; i < count; ++i) {
            Json material = Json::object();
            if (i < info.materials.size() && !info.materials[i].empty()) material.set("name", Json::string(info.materials[i]));
            look.materials.push(std::move(material));
        }
        return look;
    };
    if (toInfo.appearance || fromInfo.appearance) {
        auto joined = std::make_shared<GltfAppearance>(toInfo.appearance ? *toInfo.appearance : plain(toInfo, 0, before));
        joined->append(plain(toInfo, joined->materials.items.size(), before));
        GltfAppearance next = fromInfo.appearance ? *fromInfo.appearance : plain(fromInfo, 0, added);
        next.append(plain(fromInfo, next.materials.items.size(), added));
        if (!to.empty() && !toHasUvs) joined->removeTextures();  // alone, the writer would leave them out
        if (!from.empty() && from.findAttribute(attr::kUv) < 0) next.removeTextures();
        joined->append(next);
        toInfo.appearance = std::move(joined);
    }
    toInfo.materials.resize(before);
    for (size_t i = 0; i < added; ++i) toInfo.materials.push_back(i < fromInfo.materials.size() ? fromInfo.materials[i] : std::string());
    return true;
}

bool GltfAppearance::removeTextures() {
    const bool lost = std::any_of(images.begin(), images.end(), [](const Image& i) { return i.bytes != nullptr; });
    dropTextures(materials, [](const Json&) { return true; });
    textures = samplers = Json::array();
    images.clear();
    return lost;
}

bool loadMesh(const uint8_t* data, size_t size, const MeshLoadOptions& options, Mesh& out, MeshLoadInfo& info,
              std::string& error) {
    const PlainNumbers plain;
    const MeshFormat fmt = detectMeshFormat(data, size, options.pathHint);
    error.clear();
    info = {};
    if (!decodeMesh(fmt, data, size, options, out, info, error)) {
        if (error.empty()) error = std::string("malformed ") + meshFormatName(fmt) + " data";
        return false;
    }
    // The engine relies on finite positions and valid indices, so this is the only place that has
    // to check them.
    const uint32_t issues = validate(out, {/*checkZeroArea=*/false, Real(0)});
    for (ValidationIssue bad : {ValidationIssue::NonFinitePosition, ValidationIssue::IndexOutOfRange}) {
        if (issues & uint32_t(bad)) {
            error = std::string("unusable mesh: ") + validationIssueName(bad);
            return false;
        }
    }
    size_t zeroed = 0;
    for (CornerAttribute& a : out.corner) {
        for (Real& x : a.data) {
            if (!std::isfinite(x)) { x = Real(0); ++zeroed; }
        }
    }
    if (zeroed) info.warnings.push_back(std::to_string(zeroed) + " non-finite attribute values set to 0");
    if (options.weldPositions) weldVertices(out);
    return true;
}

bool loadMeshFile(const std::string& path, const MeshLoadOptions& options, Mesh& out, MeshLoadInfo& info,
                  std::string& error) {
    std::vector<uint8_t> bytes;
    if (!readFile(path, bytes, error)) return false;
    MeshLoadOptions opts = options;
    if (opts.pathHint.empty()) opts.pathHint = path;
    return loadMesh(bytes.data(), bytes.size(), opts, out, info, error);
}

bool saveMesh(const Mesh& mesh, const MeshSaveOptions& options, std::vector<uint8_t>& out, std::string& error) {
    const PlainNumbers plain;
    out.clear();
    switch (options.format) {
        case MeshFormat::Obj: return saveObj(mesh, options, out, error);
        case MeshFormat::Ply: return savePly(mesh, options, out, error);
        case MeshFormat::Stl: return saveStl(mesh, options, out, error);
        case MeshFormat::Glb: return saveGltfOrGlb(mesh, options, true, out, error);
        case MeshFormat::Gltf: return saveGltfOrGlb(mesh, options, false, out, error);
        case MeshFormat::Fbx: return saveFbx(mesh, options, out, error);
        default:
            error = "unsupported mesh save format";
            return false;
    }
}

bool saveMeshFile(const std::string& path, const Mesh& mesh, const MeshSaveOptions& options, std::string& error) {
    MeshSaveOptions opts = options;
    if (opts.format == MeshFormat::Unknown) opts.format = meshFormatFromPath(path);
    if (opts.format == MeshFormat::Unknown) {
        error = "unknown mesh file extension (use .obj, .ply, .stl, .glb, .gltf or .fbx): " + path;
        return false;
    }
    std::vector<uint8_t> buf;
    if (!saveMesh(mesh, opts, buf, error)) return false;
    return writeFile(path, buf.data(), buf.size(), error);
}

VisibilitySettings visibilityOf(const GltfAppearance& look) {
    VisibilitySettings settings;
    for (const Json& material : look.materials.items) {
        const Json* extensions = material.find("extensions");
        settings.seeThrough.push_back(material.getString("alphaMode", "OPAQUE") != "OPAQUE" || (extensions && extensions->find("KHR_materials_transmission")));
        settings.twoSided.push_back(material.getBool("doubleSided", false));
    }
    return settings;
}

}  // namespace optima
