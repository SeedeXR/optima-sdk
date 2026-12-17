// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "optima/mesh.h"

namespace optima {

// ---------------------------------------------------------------- minimal JSON

/// Small ordered JSON value (enough for glTF manifests and pipeline files).
class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0;
    std::string text;
    std::vector<Json> items;                               ///< Array
    std::vector<std::pair<std::string, Json>> members;     ///< Object, in document order

    Json() = default;
    static Json null() { return {}; }
    static Json boolean_(bool b) { Json j; j.type = Type::Bool; j.boolean = b; return j; }
    static Json number_(double n) { Json j; j.type = Type::Number; j.number = n; return j; }
    static Json string(std::string s) { Json j; j.type = Type::String; j.text = std::move(s); return j; }
    static Json array() { Json j; j.type = Type::Array; return j; }
    static Json object() { Json j; j.type = Type::Object; return j; }

    bool isNull() const { return type == Type::Null; }
    bool isNumber() const { return type == Type::Number; }
    bool isString() const { return type == Type::String; }
    bool isObject() const { return type == Type::Object; }
    bool isArray() const { return type == Type::Array; }
    /// Member lookup (nullptr when absent or not an object).
    const Json* find(const std::string& key) const;
    Json& set(const std::string& key, Json value);
    void push(Json value) { items.push_back(std::move(value)); }
    /// Convenience accessors with defaults.
    double getNumber(const std::string& key, double fallback) const;
    const std::string& getString(const std::string& key, const std::string& fallback) const;
    bool getBool(const std::string& key, bool fallback) const;

    /// Serialises compactly. `indent > 0` pretty-prints with that many spaces per level.
    std::string dump(int indent = 0) const;
};

/// Parses UTF-8 JSON text. On failure returns false and writes a message to `error`.
bool parseJson(const char* text, size_t length, Json& out, std::string& error);

// ---------------------------------------------------------------- mesh files

enum class MeshFormat { Unknown, Obj, Ply, Stl, Glb, Gltf };
const char* meshFormatName(MeshFormat f);
/// Format implied by a file extension (".obj", ".ply", ".stl", ".glb", ".gltf").
MeshFormat meshFormatFromPath(const std::string& path);
/// Format detected from file content (signatures of glTF binary, PLY, STL), falling back to the
/// extension hint.
MeshFormat detectMeshFormat(const uint8_t* data, size_t size, const std::string& pathHint);

struct MeshLoadInfo {
    std::vector<std::string> materials;  ///< material name per material id (empty names allowed)
    std::vector<std::string> warnings;
};

struct MeshLoadOptions {
    std::string pathHint;                 ///< file name/extension hint when content is ambiguous
    bool weldPositions = false;           ///< merge exactly identical positions (STL is per-triangle)
    bool splitPrimitivesByMaterial = true;///< glTF: give each primitive its own material id
};

struct MeshSaveOptions {
    MeshFormat format = MeshFormat::Unknown;
    std::string name = "mesh";            ///< object/mesh/node name where the format has one
    bool binary = true;                   ///< PLY: binary little endian; STL: binary
    std::vector<std::string> materials;   ///< material names written where the format supports them
    bool writeNormals = true;             ///< omit the "normal" stream when false
    bool writeUvs = true;                 ///< omit the "uv" stream when false
};

/// Decodes a mesh file held in memory. Returns false with a message in `error` on failure.
bool loadMesh(const uint8_t* data, size_t size, const MeshLoadOptions& options, Mesh& out, MeshLoadInfo& info,
              std::string& error);
bool loadMeshFile(const std::string& path, const MeshLoadOptions& options, Mesh& out, MeshLoadInfo& info,
                  std::string& error);

/// Encodes a mesh. Returns false with a message in `error` on failure.
bool saveMesh(const Mesh& mesh, const MeshSaveOptions& options, std::vector<uint8_t>& out, std::string& error);
bool saveMeshFile(const std::string& path, const Mesh& mesh, const MeshSaveOptions& options, std::string& error);

/// Reads an entire file. Returns false with a message in `error` on failure.
bool readFile(const std::string& path, std::vector<uint8_t>& out, std::string& error);
/// Writes a buffer to a file (creating or truncating it).
bool writeFile(const std::string& path, const uint8_t* data, size_t size, std::string& error);

/// Base64 encoding/decoding helpers (glTF data URIs).
std::string base64Encode(const uint8_t* data, size_t size);
bool base64Decode(const std::string& text, std::vector<uint8_t>& out);

}  // namespace optima
