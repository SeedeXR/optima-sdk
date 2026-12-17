// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "fbx.h"

#include <fbxsdk.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <tuple>

#include "optima/image.h"

namespace optima {

namespace {

/// The SDK reads from and writes to memory through this. It has to live longer than the manager, which closes it.
class MemoryStream final : public FbxStream {
public:
    MemoryStream(const uint8_t* data, size_t size) : data_(data), size_(size) {}
    explicit MemoryStream(std::vector<uint8_t>& out) : out_(&out) {}
    int plugin = -1;  ///< number of the reader or writer

    EState GetState() override { return open_ ? eOpen : eClosed; }
    bool Open(void*) override {
        at_ = 0;
        return open_ = true;
    }
    bool Close() override {
        at_ = 0;
        open_ = false;
        return true;
    }
    bool Flush() override { return true; }
    size_t Write(const void* from, FbxUInt64 count) override {
        if (!out_) return 0;
        if (out_->size() < at_ + count) out_->resize(at_ + size_t(count));
        std::memcpy(out_->data() + at_, from, size_t(count));
        at_ += size_t(count);
        return size_t(count);
    }
    size_t Read(void* to, FbxUInt64 count) const override {
        const uint8_t* from = out_ ? out_->data() : data_;
        const size_t n = at_ < end() ? std::min(size_t(count), end() - at_) : 0;
        if (n > 0) std::memcpy(to, from + at_, n);
        at_ += n;
        return n;
    }
    int GetReaderID() const override { return plugin; }
    int GetWriterID() const override { return plugin; }
    void Seek(const FbxInt64& offset, const FbxFile::ESeekPos& from) override {
        SetPosition(offset + (from == FbxFile::eBegin ? 0 : from == FbxFile::eCurrent ? FbxInt64(at_) : FbxInt64(end())));
    }
    FbxInt64 GetPosition() const override { return FbxInt64(at_); }
    void SetPosition(FbxInt64 position) override { at_ = size_t(std::max<FbxInt64>(position, 0)); }
    int GetError() const override { return 0; }
    void ClearError() override {}

private:
    size_t end() const { return out_ ? out_->size() : size_; }
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    std::vector<uint8_t>* out_ = nullptr;
    mutable size_t at_ = 0;
    bool open_ = false;
};

struct Destroy {
    void operator()(FbxManager* m) const { m->Destroy(); }  // with everything made from it
};
using Manager = std::unique_ptr<FbxManager, Destroy>;

using Bytes = std::shared_ptr<const std::vector<uint8_t>>;

std::string baseName(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

/// The texels with four channels; empty for files that cannot be decoded here.
Image texels(const Bytes& bytes) {
    Image image;
    std::string error;
    if (bytes && !loadImage(bytes->data(), bytes->size(), image, {}, &error)) image = {};
    return image;
}

template <class Fn>
void forEachTexel(const Image& image, const Fn& fn) {
    Real texel[4];
    for (uint32_t y = 0; y < image.height; ++y) {
        for (uint32_t x = 0; x < image.width; ++x) {
            image.texelClamped(int(x), int(y), texel);
            fn(texel);
        }
    }
}

Json numbers(std::initializer_list<double> values) {
    Json list = Json::array();
    for (double v : values) list.push(Json::number_(v));
    return list;
}

/// Turns the materials of a scene into those of glTF.
class LookReader {
public:
    LookReader(const std::string& directory, MeshLoadInfo& info) : directory_(directory), info_(info) {
        look_->materials = look_->textures = look_->samplers = Json::array();
    }

    std::map<std::string, Bytes> embedded;  ///< by the name that the file gives them, folder included

    Index materialId(FbxSurfaceMaterial* material, bool twoSided) {
        const auto [at, fresh] = ids_.emplace(std::tuple{material, twoSided, material && usesSecondSet(*material)}, Index(info_.materials.size()));
        if (fresh) {
            info_.materials.push_back(material ? material->GetName() : "default");
            Json look = Json::object();
            if (material) {
                look = convert(*material);
            } else {  // light grey and matt, as other programs show it; that of glTF is metal
                Json surface = Json::object();
                surface.set("baseColorFactor", numbers({0.8, 0.8, 0.8, 1}));
                surface.set("metallicFactor", Json::number_(0));
                look.set("pbrMetallicRoughness", std::move(surface));
            }
            look.set("name", Json::string(info_.materials.back()));
            if (twoSided) look.set("doubleSided", Json::boolean_(true));
            look_->materials.push(std::move(look));
        }
        return at->second;
    }
    std::shared_ptr<GltfAppearance> result() const { return look_->empty() ? nullptr : look_; }

    /// Blender and optima keep the metal in the strength of reflections. Elsewhere plain plastic has half of that too.
    bool reflectionIsMetal = false;
    std::string secondSet;  ///< name of the second set of texture coordinates of the mesh at hand

private:
    /// Whether a texture lies on the second set of the mesh at hand. Meshes can share a material and number their sets differently.
    bool usesSecondSet(const FbxSurfaceMaterial& m) const {
        if (secondSet.empty()) return false;
        for (FbxProperty p = m.GetFirstProperty(); p.IsValid(); p = m.GetNextProperty(p)) {
            const FbxFileTexture* texture = p.GetSrcObject<FbxFileTexture>(0);
            if (texture && secondSet == texture->UVSet.Get().Buffer()) return true;
        }
        return false;
    }

    /// The first of the named properties that the material has. Each program has its own names.
    static FbxProperty find(const FbxSurfaceMaterial& m, std::initializer_list<const char*> names) {
        for (const char* name : names) {
            const FbxProperty p = m.FindPropertyHierarchical(name);
            if (p.IsValid()) return p;
        }
        return {};
    }
    static double number(const FbxProperty& p, double otherwise) { return p.IsValid() ? double(p.Get<FbxDouble>()) : otherwise; }

    /// A reference to the texture of the property, or null.
    Json textureOf(const FbxProperty& p) {
        if (!p.IsValid()) return {};
        FbxFileTexture* texture = p.GetSrcObject<FbxFileTexture>(0);
        if (!texture) {
            if (FbxLayeredTexture* layers = p.GetSrcObject<FbxLayeredTexture>(0)) texture = layers->GetSrcObject<FbxFileTexture>(0);
        }
        if (!texture) return {};
        const int image = imageId(*texture);
        if (image < 0) return {};
        Json t = Json::object();
        t.set("source", Json::number_(image));
        const bool clampU = texture->GetWrapModeU() == FbxTexture::eClamp, clampV = texture->GetWrapModeV() == FbxTexture::eClamp;
        if (clampU || clampV) {
            Json sampler = Json::object();
            if (clampU) sampler.set("wrapS", Json::number_(33071));
            if (clampV) sampler.set("wrapT", Json::number_(33071));
            t.set("sampler", Json::number_(double(look_->samplers.items.size())));
            look_->samplers.push(std::move(sampler));
        }
        Json reference = Json::object();
        reference.set("index", Json::number_(double(look_->textures.items.size())));
        look_->textures.push(std::move(t));
        if (!secondSet.empty() && secondSet == texture->UVSet.Get().Buffer()) reference.set("texCoord", Json::number_(1));
        const double su = texture->GetScaleU(), sv = texture->GetScaleV(), tu = texture->GetTranslationU(), tv = texture->GetTranslationV();
        if (su != 1 || sv != 1 || tu != 0 || tv != 0) {  // V points down here
            Json transform = Json::object(), extensions = Json::object();
            transform.set("scale", numbers({su, sv}));
            transform.set("offset", numbers({tu, 1 - sv - tv}));
            extensions.set("KHR_texture_transform", std::move(transform));
            reference.set("extensions", std::move(extensions));
        }
        return reference;
    }

    int imageId(const FbxFileTexture& texture) {
        const std::string relative = texture.GetRelativeFileName(), name = baseName(relative.empty() ? texture.GetFileName() : relative);
        if (name.empty()) return -1;
        const auto [at, fresh] = images_.emplace(texture.GetFileName(), -1);
        if (!fresh) return at->second;
        Bytes bytes;
        // Inside under its full name, beside the file, or inside under the same name in another folder. The absolute path
        // is one of somebody else's computer.
        if (const auto inside = embedded.find(texture.GetFileName()); inside != embedded.end()) bytes = inside->second;
        for (std::string path : {relative, name}) {
            std::replace(path.begin(), path.end(), '\\', '/');
            std::vector<uint8_t> file;
            std::string error;
            if (bytes || path.empty() || !readFile(directory_ + path, file, error)) continue;
            bytes = std::make_shared<const std::vector<uint8_t>>(std::move(file));
        }
        if (!bytes) {
            const auto inside = std::find_if(embedded.begin(), embedded.end(), [&](const auto& e) { return baseName(e.first) == name; });
            if (inside != embedded.end()) bytes = inside->second;
        }
        if (bytes && !imageMimeType(*bytes)) {  // TGA and BMP, which glTF does not know
            const Image image = texels(bytes);
            std::vector<uint8_t> png;
            std::string error;
            bytes = !image.empty() && saveImage(image, ImageFormat::PNG, {}, png, &error) ? std::make_shared<const std::vector<uint8_t>>(std::move(png)) : nullptr;
        }
        if (!bytes) {
            info_.warnings.push_back("image " + name + " could not be read and is left out");
            return -1;
        }
        GltfAppearance::Image image;
        image.properties = Json::object();
        image.properties.set("name", Json::string(name));
        image.bytes = std::move(bytes);
        at->second = int(look_->images.size());
        look_->images.push_back(std::move(image));
        return at->second;
    }

    /// Leaves and fences are there or not; glass and smoke are something in between. FBX does not say which it is.
    bool isCutOut(size_t image) {
        const auto [at, fresh] = cutOut_.emplace(image, false);
        if (!fresh) return at->second;
        const Image t = texels(look_->images[image].bytes);
        size_t between = 0;
        forEachTexel(t, [&](const Real* c) { between += c[3] > Real(0.1) && c[3] < Real(0.9); });
        return at->second = between * 5 <= t.texelCount();
    }

    Json convert(const FbxSurfaceMaterial& m) {
        Json material = Json::object(), surface = Json::object();
        const FbxProperty colour = find(m, {"Maya|TEX_color_map", "Maya|baseColor", "Maya|base_color", "3dsMax|Parameters|base_color_map", FbxSurfaceMaterial::sDiffuse});
        double alpha = 1;
        auto brightness = [](const FbxDouble3& c) { return (c[0] + c[1] + c[2]) / 3; };
        const FbxProperty through = find(m, {FbxSurfaceMaterial::sTransparentColor}), amount = find(m, {FbxSurfaceMaterial::sTransparencyFactor});
        if (const FbxProperty opacity = find(m, {"Maya|opacity", "Maya|geometryOpacity", "Opacity"}); opacity.IsValid()) {
            alpha = opacity.GetPropertyDataType().GetType() == eFbxDouble3 ? brightness(opacity.Get<FbxDouble3>()) : number(opacity, 1);
        } else if (through.IsValid()) {
            alpha = 1 - number(amount, 1) * brightness(through.Get<FbxDouble3>());
        }
        alpha = std::clamp(alpha, 0.0, 1.0);
        Json texture = textureOf(colour);
        const bool inTexture = (through.IsValid() && through.GetSrcObject<FbxFileTexture>(0)) || (amount.IsValid() && amount.GetSrcObject<FbxFileTexture>(0));
        bool cutOut = false;
        if (!texture.isNull()) {
            if (inTexture) {
                alpha = 1;
                cutOut = isCutOut(size_t(look_->textures.items[size_t(texture.getNumber("index", 0))].getNumber("source", 0)));
            }
            surface.set("baseColorTexture", std::move(texture));
        }
        if (colour.IsValid()) {
            FbxDouble3 c(1, 1, 1);  // a texture takes the place of the colour
            if (!surface.find("baseColorTexture")) {
                c = colour.Get<FbxDouble3>();
                const double factor = number(find(m, {FbxSurfaceMaterial::sDiffuseFactor}), 1);
                for (int k = 0; k < 3; ++k) c[k] = std::clamp(c[k] * factor, 0.0, 1.0);
            }
            surface.set("baseColorFactor", numbers({c[0], c[1], c[2], alpha}));
        }
        // The exponent of the highlight and its way to roughness are those that other programs use with FBX.
        const double shininess = number(find(m, {FbxSurfaceMaterial::sShininess}), -1);
        double roughness = shininess >= 0 ? 1 - std::sqrt(shininess) / 10 : 1;
        roughness = number(find(m, {"Maya|specularRoughness", "Maya|specular_roughness", "Maya|roughness"}), roughness);
        surface.set("roughnessFactor", Json::number_(std::clamp(roughness, 0.0, 1.0)));
        double metal = reflectionIsMetal ? number(find(m, {FbxSurfaceMaterial::sReflectionFactor}), 0) : 0;
        metal = number(find(m, {"Maya|metalness", "Maya|baseMetalness", "Maya|base_metalness", "Maya|metallic"}), metal);
        surface.set("metallicFactor", Json::number_(std::clamp(metal, 0.0, 1.0)));
        if (cutOut) material.set("alphaMode", Json::string("MASK"));
        else if (alpha < 1 || (inTexture && surface.find("baseColorTexture"))) material.set("alphaMode", Json::string("BLEND"));
        material.set("pbrMetallicRoughness", std::move(surface));
        // Not those for bumps: they hold heights.
        for (const char* name : {"Maya|TEX_normal_map", "Maya|normalCamera", FbxSurfaceMaterial::sNormalMap}) {
            if (name == std::string("Maya|normalCamera") && number(find(m, {"Maya|normalCameraUsedAs"}), 1) == 0) continue;
            Json normal = textureOf(find(m, {name}));
            if (normal.isNull()) continue;
            material.set("normalTexture", std::move(normal));
            break;
        }
        const FbxProperty glow = find(m, {"Maya|TEX_emissive_map", "Maya|emissionColor", FbxSurfaceMaterial::sEmissive});
        const double strength = std::clamp(number(find(m, {"Maya|emission", "Maya|emissionLuminance", FbxSurfaceMaterial::sEmissiveFactor}), 1), 0.0, 1.0);
        Json light = textureOf(glow);
        if (!light.isNull()) {
            material.set("emissiveTexture", std::move(light));
            material.set("emissiveFactor", numbers({strength, strength, strength}));
        } else if (glow.IsValid()) {
            const FbxDouble3 c = glow.Get<FbxDouble3>();
            if (c[0] * strength > 0 || c[1] * strength > 0 || c[2] * strength > 0) {
                material.set("emissiveFactor", numbers({std::clamp(c[0] * strength, 0.0, 1.0), std::clamp(c[1] * strength, 0.0, 1.0), std::clamp(c[2] * strength, 0.0, 1.0)}));
            }
        }
        return material;
    }

    std::string directory_;
    MeshLoadInfo& info_;
    std::shared_ptr<GltfAppearance> look_ = std::make_shared<GltfAppearance>();
    std::map<std::tuple<FbxSurfaceMaterial*, bool, bool>, Index> ids_;  // looked up, never walked through
    std::map<std::string, int> images_;
    std::map<size_t, bool> cutOut_;
};

FbxCallback::State keepEmbedded(void* to, FbxClassId, const char* name, const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    if (bytes && size > 0) static_cast<LookReader*>(to)->embedded[name] = std::make_shared<const std::vector<uint8_t>>(bytes, bytes + size);
    return FbxCallback::eHandled;  // never to the disk
}

/// Value of a layer element at a corner, in whichever of its ways the file stores them.
template <class T>
bool elementAt(const FbxLayerElementTemplate<T>* e, int point, int corner, int polygon, T& value) {
    int i = 0;
    switch (e->GetMappingMode()) {
        case FbxLayerElement::eByControlPoint: i = point; break;
        case FbxLayerElement::eByPolygonVertex: i = corner; break;
        case FbxLayerElement::eByPolygon: i = polygon; break;
        case FbxLayerElement::eAllSame: break;
        default: return false;
    }
    if (e->GetReferenceMode() != FbxLayerElement::eDirect) {
        if (i < 0 || i >= e->GetIndexArray().GetCount()) return false;
        i = e->GetIndexArray().GetAt(i);
    }
    if (i < 0 || i >= e->GetDirectArray().GetCount()) return false;
    value = e->GetDirectArray().GetAt(i);
    return true;
}

void addMesh(FbxNode& node, FbxMesh& mesh, double metres, LookReader& look, Mesh& out) {
    const FbxAMatrix geometry(node.GetGeometricTranslation(FbxNode::eSourcePivot), node.GetGeometricRotation(FbxNode::eSourcePivot), node.GetGeometricScaling(FbxNode::eSourcePivot));
    const FbxAMatrix world = node.EvaluateGlobalTransform() * geometry;
    const bool mirrored = world.Determinant() < 0;
    const FbxAMatrix turn = world.Inverse().Transpose();  // for normals

    look.secondSet = mesh.GetElementUVCount() > 1 ? mesh.GetElementUV(1)->GetName() : "";
    Mesh part;
    const int points = mesh.GetControlPointsCount(), polygons = mesh.GetPolygonCount();
    for (int i = 0; i < points; ++i) {
        const FbxVector4 p = world.MultT(mesh.GetControlPointAt(i));
        part.addVertex({Real(p[0] * metres), Real(p[1] * metres), Real(p[2] * metres)});
    }
    const FbxGeometryElementNormal* normals = mesh.GetElementNormal(0);
    const FbxGeometryElementUV* uvs[2] = {mesh.GetElementUV(0), mesh.GetElementUV(1)};
    const FbxGeometryElementVertexColor* colours = mesh.GetElementVertexColor(0);
    const FbxGeometryElementMaterial* materials = mesh.GetElementMaterial(0);
    const int atNormal = normals ? part.requireAttribute(attr::kNormal, 3) : -1, atColour = colours ? part.requireAttribute(attr::kColor, 4) : -1;
    int atUv[2] = {-1, -1};
    for (int k = 0; k < 2; ++k) if (uvs[k]) atUv[k] = part.requireAttribute(k ? attr::kUv1 : attr::kUv, 2);

    for (int f = 0; f < polygons; ++f) {
        if (mesh.GetPolygonSize(f) != 3) continue;
        int order[3] = {0, mirrored ? 2 : 1, mirrored ? 1 : 2}, at[3];
        for (int k = 0; k < 3; ++k) at[k] = mesh.GetPolygonVertex(f, order[k]);
        if (std::min({at[0], at[1], at[2]}) < 0 || std::max({at[0], at[1], at[2]}) >= points) continue;
        int slot = 0;
        if (materials) {  // always numbers of the materials of the node
            const int i = materials->GetMappingMode() == FbxLayerElement::eByPolygon ? f : 0;
            slot = i < materials->GetIndexArray().GetCount() ? materials->GetIndexArray().GetAt(i) : -1;
        }
        const Index t = part.addTriangle(Index(at[0]), Index(at[1]), Index(at[2]), 0);
        part.materials.resize(t);
        part.materials.push_back(look.materialId(slot >= 0 && slot < node.GetMaterialCount() ? node.GetMaterial(slot) : nullptr, node.mCullingType == FbxNode::eCullingOff));
        for (int k = 0; k < 3; ++k) {
            const int corner = mesh.GetPolygonVertexIndex(f) + order[k];
            FbxVector4 n;
            if (normals && elementAt(normals, at[k], corner, f, n)) {
                n[3] = 0;
                FbxVector4 m = turn.MultT(n) - turn.MultT(FbxVector4(0, 0, 0, 0));
                m.Normalize();
                for (int j = 0; j < 3; ++j) part.corner[size_t(atNormal)].at(t, k)[j] = Real(m[j]);
            }
            FbxColor c(1, 1, 1, 1);
            if (colours) {
                elementAt(colours, at[k], corner, f, c);
                Real* to = part.corner[size_t(atColour)].at(t, k);
                to[0] = Real(c.mRed);
                to[1] = Real(c.mGreen);
                to[2] = Real(c.mBlue);
                to[3] = Real(c.mAlpha);
            }
            for (int s = 0; s < 2; ++s) {
                FbxVector2 uv;
                if (!uvs[s] || !elementAt(uvs[s], at[k], corner, f, uv)) continue;
                part.corner[size_t(atUv[s])].at(t, k)[0] = Real(uv[0]);
                part.corner[size_t(atUv[s])].at(t, k)[1] = Real(1 - uv[1]);  // V points up in the file
            }
        }
    }
    appendPart(out, part);
}

/// Adds all meshes below `root`, in order. Without recursion, as files can nest as deep as they like.
void addMeshes(FbxNode& root, double metres, LookReader& look, Mesh& out, MeshLoadInfo& info) {
    bool skinned = false;
    std::vector<FbxNode*> open{&root};
    while (!open.empty()) {
        FbxNode& node = *open.back();
        open.pop_back();
        node.EvaluateGlobalTransform();  // from the top down: the SDK recurses to the last one it knows
        if (FbxMesh* mesh = node.GetMesh()) {
            addMesh(node, *mesh, metres, look, out);
            skinned = skinned || mesh->GetDeformerCount(FbxDeformer::eSkin) > 0;
        }
        int children = node.GetChildCount();
        if (node.GetLodGroup() && children > 1) {  // the same thing several times, finest first
            info.warnings.push_back(std::string("only the finest level of ") + node.GetName() + " is read");
            children = 1;
        }
        while (children > 0) open.push_back(node.GetChild(--children));
    }
    if (skinned) info.warnings.push_back("skeletons are not read: the mesh is in the pose of the file, without weights");
}

Manager newManager() {
    Manager manager(FbxManager::Create());
    if (manager) manager->SetIOSettings(FbxIOSettings::Create(manager.get(), IOSROOT));
    return manager;
}

}  // namespace

bool loadFbx(const uint8_t* data, size_t size, const std::string& pathHint, Mesh& out, MeshLoadInfo& info, std::string& error) {
    out.clear();
    MemoryStream stream(data, size);
    const Manager manager = newManager();
    if (!manager) {
        error = "the FBX SDK does not start";
        return false;
    }
    FbxIOSettings& settings = *manager->GetIOSettings();
    settings.SetBoolProp(IMP_FBX_ANIMATION, false);
    const size_t slash = pathHint.find_last_of("/\\");
    LookReader look(slash == std::string::npos ? "" : pathHint.substr(0, slash + 1), info);
    stream.plugin = manager->GetIOPluginRegistry()->FindReaderIDByExtension("fbx");
    FbxImporter* importer = FbxImporter::Create(manager.get(), "");
    FbxScene* scene = FbxScene::Create(manager.get(), "");
    FbxEmbeddedFileCallback* images = FbxEmbeddedFileCallback::Create(manager.get(), "");
    images->RegisterReadFunction(keepEmbedded, &look);
    bool read = importer->Initialize(&stream, nullptr, -1, &settings);
    if (read) {
        importer->SetEmbeddedFileReadCallback(images);
        read = importer->Import(scene);
    }
    if (!read) {
        error = std::string("cannot read FBX: ") + importer->GetStatus().GetErrorString();
        return false;
    }
    FbxAxisSystem(FbxAxisSystem::eMayaYUp).DeepConvertScene(scene);
    FbxGeometryConverter converter(manager.get());
    FbxArray<FbxNode*> damaged;  // polygons of one or two corners, for instance: one is enough to lose the mesh
    converter.RemoveBadPolygonsFromMeshes(scene, &damaged);
    if (damaged.GetCount() > 0) info.warnings.push_back("damaged polygons are left out, in " + std::to_string(damaged.GetCount()) + " meshes");
    converter.Triangulate(scene, true);
    if (const FbxDocumentInfo* from = scene->GetSceneInfo()) {
        const std::string program = from->Original_ApplicationName.Get().Buffer();
        look.reflectionIsMetal = program.rfind("Blender", 0) == 0 || program == "optima";
    }
    addMeshes(*scene->GetRootNode(), scene->GetGlobalSettings().GetSystemUnit().GetScaleFactor() / 100, look, out, info);
    info.appearance = look.result();
    if (out.empty()) {
        error = "FBX contains no meshes";
        return false;
    }
    return true;
}

namespace {

using ImagesToWrite = std::map<std::string, Bytes>;  ///< by the name under which the materials mention them

FbxCallback::State giveEmbedded(void* from, FbxClassId, const char* name, const void** data, size_t* size) {
    const auto& images = *static_cast<ImagesToWrite*>(from);
    const auto at = images.find(baseName(name));
    if (at == images.end()) return FbxCallback::eFailure;
    *data = at->second->data();
    *size = at->second->size();
    return FbxCallback::eHandled;
}

double member(const Json* j, const char* name, double otherwise) { return j ? j->getNumber(name, otherwise) : otherwise; }

FbxDouble3 colourOf(const Json* j, const char* name, FbxDouble3 otherwise) {
    const Json* list = j ? j->find(name) : nullptr;
    if (!list || list->items.size() < 3) return otherwise;
    return {list->items[0].number, list->items[1].number, list->items[2].number};
}

class LookWriter {
public:
    LookWriter(FbxScene& scene, const GltfAppearance* look) : scene_(scene), look_(look) {}
    ImagesToWrite images;
    bool losesMaps = false, losesTint = false;  ///< what has no place in FBX

    FbxSurfaceMaterial* material(size_t id, const std::string& name) {
        FbxSurfacePhong* m = FbxSurfacePhong::Create(&scene_, name.c_str());
        const Json* from = look_ && id < look_->materials.items.size() ? &look_->materials.items[id] : nullptr;
        const Json* surface = from ? from->find("pbrMetallicRoughness") : nullptr;
        const Json* colour = surface ? surface->find("baseColorFactor") : nullptr;
        const double alpha = colour && colour->items.size() > 3 ? colour->items[3].number : 1;
        double roughness = member(surface, "roughnessFactor", 1), metal = from ? member(surface, "metallicFactor", 1) : 0.0;
        if (surface && surface->find("metallicRoughnessTexture")) {  // FBX has no such map: the average comes closest
            losesMaps = true;
            const Bytes bytes = imageOf(*surface->find("metallicRoughnessTexture"));
            const auto [at, fresh] = averages_.emplace(bytes, std::pair{0.5, 0.0});
            if (const Image map = fresh ? texels(bytes) : Image(); !map.empty()) {
                double green = 0, blue = 0;
                forEachTexel(map, [&](const Real* c) { green += double(c[1]); blue += double(c[2]); });
                at->second = {green / double(map.texelCount()), blue / double(map.texelCount())};
            }
            roughness *= at->second.first;
            metal *= at->second.second;
        }
        losesMaps = losesMaps || (from && from->find("occlusionTexture"));
        const FbxDouble3 tint = colourOf(surface, "baseColorFactor", {1, 1, 1});
        losesTint = losesTint || (surface && surface->find("baseColorTexture") && (tint[0] < 1 || tint[1] < 1 || tint[2] < 1));
        const double smooth = 10 * (1 - roughness);
        m->Diffuse.Set(tint);
        m->DiffuseFactor.Set(1);
        m->Ambient.Set({0, 0, 0});
        m->Specular.Set({1, 1, 1});
        m->SpecularFactor.Set(0.25);  // what 4% of reflected light, as in glTF, amounts to in other programs
        m->Shininess.Set(smooth * smooth);
        m->ReflectionFactor.Set(metal);
        m->Emissive.Set(colourOf(from, "emissiveFactor", {0, 0, 0}));
        m->EmissiveFactor.Set(1);
        const std::string none, mode = from ? from->getString("alphaMode", none) : none;
        m->TransparentColor.Set({1, 1, 1});
        m->TransparencyFactor.Set(mode == "BLEND" ? 1 - alpha : 0);
        if (FbxFileTexture* t = texture(surface, "baseColorTexture")) {
            m->Diffuse.ConnectSrcObject(t);
            if (!mode.empty() && mode != "OPAQUE") m->TransparentColor.ConnectSrcObject(t);
        }
        if (FbxFileTexture* t = texture(from, "normalTexture")) m->NormalMap.ConnectSrcObject(t);
        if (FbxFileTexture* t = texture(from, "emissiveTexture")) m->Emissive.ConnectSrcObject(t);
        return m;
    }

private:
    static int index(const Json* j, const char* name) { return int(std::clamp(member(j, name, -1), -1.0, 1e9)); }

    Bytes imageOf(const Json& reference) const {
        const int at = index(&reference, "index");
        const int image = at >= 0 && size_t(at) < look_->textures.items.size() ? index(&look_->textures.items[size_t(at)], "source") : -1;
        return image >= 0 && size_t(image) < look_->images.size() ? look_->images[size_t(image)].bytes : nullptr;
    }

    FbxFileTexture* texture(const Json* from, const char* name) {
        const Json* reference = from ? from->find(name) : nullptr;
        if (!reference || !imageOf(*reference)) return nullptr;
        const Json& source = look_->textures.items[size_t(index(reference, "index"))];
        const std::string file = fileName(size_t(index(&source, "source")));
        FbxFileTexture* t = FbxFileTexture::Create(&scene_, file.c_str());
        // A place that does not exist. Without one, the SDK writes down the folder in which the program runs.
        t->SetFileName(("C:/" + file).c_str());
        t->SetRelativeFileName(file.c_str());
        t->SetTextureUse(FbxTexture::eStandard);
        t->SetMappingType(FbxTexture::eUV);
        t->SetMaterialUse(FbxFileTexture::eModelMaterial);
        t->UVSet.Set(index(reference, "texCoord") == 1 ? attr::kUv1 : attr::kUv);
        const int sampler = index(&source, "sampler");
        if (sampler >= 0 && size_t(sampler) < look_->samplers.items.size()) {
            const Json& s = look_->samplers.items[size_t(sampler)];
            t->SetWrapMode(s.getNumber("wrapS", 0) == 33071 ? FbxTexture::eClamp : FbxTexture::eRepeat, s.getNumber("wrapT", 0) == 33071 ? FbxTexture::eClamp : FbxTexture::eRepeat);
        }
        const Json* extensions = reference->find("extensions");
        if (const Json* transform = extensions ? extensions->find("KHR_texture_transform") : nullptr) {
            auto pair = [&](const char* key, double otherwise, int k) {
                const Json* list = transform->find(key);
                return list && list->items.size() == 2 ? list->items[size_t(k)].number : otherwise;
            };
            t->SetScale(pair("scale", 1, 0), pair("scale", 1, 1));
            t->SetTranslation(pair("offset", 0, 0), 1 - pair("scale", 1, 1) - pair("offset", 0, 1));  // V points up there
        }
        return t;
    }

    /// The name of the image with the ending of its type, and a number where two would be the same.
    std::string fileName(size_t image) {
        const auto [at, fresh] = names_.emplace(image, "");
        if (!fresh) return at->second;
        const GltfAppearance::Image& from = look_->images[image];
        const std::string type = imageMimeType(*from.bytes), none;
        const std::string ending = type == "image/jpeg" ? ".jpg" : type == "image/vnd-ms.dds" ? ".dds" : "." + type.substr(6);
        std::string stem = baseName(from.properties.getString("name", none));
        if (const size_t dot = stem.find_last_of('.'); dot != std::string::npos && stem.size() - dot <= 5) stem.resize(dot);
        if (stem.empty()) stem = "image" + std::to_string(image);
        auto taken = [&](std::string name) {  // also by one that differs in capitals only
            for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
            return !lowerNames_.insert(name).second;
        };
        while (taken(stem + ending)) stem += "_" + std::to_string(image);
        images[stem + ending] = from.bytes;
        return at->second = stem + ending;
    }

    FbxScene& scene_;
    const GltfAppearance* look_;
    std::map<size_t, std::string> names_;
    std::set<std::string> lowerNames_;
    std::map<Bytes, std::pair<double, double>> averages_;  ///< roughness and metal; looked up, never walked through
};

}  // namespace

bool saveFbx(const Mesh& mesh, const MeshSaveOptions& options, std::vector<uint8_t>& out, std::string& error) {
    out.clear();
    MemoryStream stream(out);
    const Manager manager = newManager();
    if (!manager) {
        error = "the FBX SDK does not start";
        return false;
    }
    FbxScene* scene = FbxScene::Create(manager.get(), "");
    scene->GetGlobalSettings().SetAxisSystem(FbxAxisSystem::MayaYUp);
    scene->GetGlobalSettings().SetSystemUnit(FbxSystemUnit::cm);
    FbxDocumentInfo* from = FbxDocumentInfo::Create(manager.get(), "");
    from->Original_ApplicationName.Set("optima");
    from->LastSaved_ApplicationName.Set("optima");
    scene->SetSceneInfo(from);
    const std::string name = options.name.empty() ? "mesh" : options.name;
    FbxMesh* to = FbxMesh::Create(scene, name.c_str());
    FbxNode* node = FbxNode::Create(scene, name.c_str());
    node->SetNodeAttribute(to);
    const bool oneSided = options.appearance && std::none_of(options.appearance->materials.items.begin(), options.appearance->materials.items.end(), [](const Json& m) { return m.getBool("doubleSided", false); });
    node->mCullingType = oneSided ? FbxNode::eCullingOnCCW : FbxNode::eCullingOff;  // for the whole object only
    scene->GetRootNode()->AddChild(node);

    to->InitControlPoints(int(mesh.vertexCount()));
    for (Index v = 0; v < mesh.vertexCount(); ++v) {
        const Vec3 p = mesh.positions[v];
        to->SetControlPointAt(FbxVector4(double(p.x) * 100, double(p.y) * 100, double(p.z) * 100), int(v));
    }
    const bool hasMaterials = mesh.materials.size() == mesh.triangleCount();
    LookWriter look(*scene, options.appearance.get());
    if (hasMaterials || !options.materials.empty()) {
        size_t count = options.materials.size();
        if (hasMaterials) for (Index m : mesh.materials) count = std::max(count, size_t(m) + 1);
        for (size_t m = 0; m < count; ++m) {
            node->AddMaterial(look.material(m, m < options.materials.size() && !options.materials[m].empty() ? options.materials[m] : "material_" + std::to_string(m)));
        }
        FbxGeometryElementMaterial* e = to->CreateElementMaterial();
        e->SetMappingMode(FbxLayerElement::eByPolygon);
        e->SetReferenceMode(FbxLayerElement::eIndexToDirect);
    }
    for (Index t = 0; t < mesh.triangleCount(); ++t) {
        to->BeginPolygon(hasMaterials ? int(mesh.materials[t]) : 0, -1, -1, false);
        for (size_t k = 0; k < 3; ++k) to->AddPolygon(int(mesh.indices[size_t(t) * 3 + k]));
        to->EndPolygon();
    }
    const Index corners = Index(mesh.indices.size());
    const int normals = mesh.findAttribute(attr::kNormal), colours = mesh.findAttribute(attr::kColor);
    if (options.writeNormals && normals >= 0 && mesh.corner[size_t(normals)].dim == 3) {
        FbxGeometryElementNormal* e = to->CreateElementNormal();
        e->SetMappingMode(FbxLayerElement::eByPolygonVertex);
        e->SetReferenceMode(FbxLayerElement::eDirect);
        for (Index c = 0; c < corners; ++c) {
            const Real* n = mesh.corner[size_t(normals)].at(c / 3, c % 3);
            e->GetDirectArray().Add(FbxVector4(n[0], n[1], n[2], 0));
        }
    }
    if (colours >= 0 && mesh.corner[size_t(colours)].dim >= 3) {  // before the UVs: after two of them it goes second, behind an empty one
        const CornerAttribute& from = mesh.corner[size_t(colours)];
        FbxGeometryElementVertexColor* e = to->CreateElementVertexColor();
        e->SetMappingMode(FbxLayerElement::eByPolygonVertex);
        e->SetReferenceMode(FbxLayerElement::eIndexToDirect);  // Maya shows others in white
        for (Index c = 0; c < corners; ++c) {
            const Real* v = from.at(c / 3, c % 3);
            e->GetDirectArray().Add(FbxColor(v[0], v[1], v[2], from.dim > 3 ? v[3] : 1));
            e->GetIndexArray().Add(int(c));
        }
    }
    for (const char* set : {attr::kUv, attr::kUv1}) {
        const int at = mesh.findAttribute(set);
        if (!options.writeUvs || at < 0 || mesh.corner[size_t(at)].dim != 2) continue;
        FbxGeometryElementUV* e = to->CreateElementUV(set);
        e->SetMappingMode(FbxLayerElement::eByPolygonVertex);
        e->SetReferenceMode(FbxLayerElement::eIndexToDirect);
        // Corners that share a vertex and its coordinates share an entry. Programs tell seams by that.
        std::map<std::pair<Index, std::pair<Real, Real>>, int> known;
        for (Index c = 0; c < corners; ++c) {
            const Real* uv = mesh.corner[size_t(at)].at(c / 3, c % 3);
            const auto [entry, fresh] = known.emplace(std::pair{mesh.indices[c], std::pair{uv[0], uv[1]}}, e->GetDirectArray().GetCount());
            if (fresh) e->GetDirectArray().Add(FbxVector2(uv[0], 1 - double(uv[1])));
            e->GetIndexArray().Add(entry->second);
        }
    }

    FbxIOSettings& settings = *manager->GetIOSettings();
    settings.SetBoolProp(EXP_FBX_EMBEDDED, !look.images.empty());
    stream.plugin = manager->GetIOPluginRegistry()->FindWriterIDByExtension("fbx");
    FbxExporter* exporter = FbxExporter::Create(manager.get(), "");
    FbxEmbeddedFileCallback* images = FbxEmbeddedFileCallback::Create(manager.get(), "");
    images->RegisterWriteFunction(giveEmbedded, &look.images);
    bool written = exporter->Initialize(&stream, nullptr, -1, &settings);
    if (written) {
        exporter->SetEmbeddedFileWriteCallback(images);
        written = exporter->Export(scene);
    }
    if (!written) error = std::string("cannot write FBX: ") + exporter->GetStatus().GetErrorString();
    if (look.losesTint && options.warnings) options.warnings->push_back("FBX shows textures without the colour that tints them");
    if (look.losesMaps && options.warnings) options.warnings->push_back("FBX has no place for maps of roughness, metal and occlusion: averages are written");
    return written;
}

}  // namespace optima
