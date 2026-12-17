// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <string>
#include <vector>

#include "optima/io.h"

namespace optima {

// Only in builds with OPTIMA_FBX_SDK, the folder of the Autodesk FBX SDK, which has a licence of its own.

/// Takes over all meshes of the scene in metres and Y up, as in glTF, with materials and the images they use.
bool loadFbx(const uint8_t* data, size_t size, const std::string& pathHint, Mesh& out, MeshLoadInfo& info, std::string& error);
/// Writes a binary file in centimetres and Y up, with images inside.
bool saveFbx(const Mesh& mesh, const MeshSaveOptions& options, std::vector<uint8_t>& out, std::string& error);

/// Type of an image file, told by its first bytes; nullptr for anything else (src/io.cpp).
const char* imageMimeType(const std::vector<uint8_t>& bytes);
/// Appends a part of a file. Parts without vertex colours are white beside those that have some (src/io.cpp).
bool appendPart(Mesh& out, Mesh& part);

}  // namespace optima
