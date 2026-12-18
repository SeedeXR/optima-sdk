// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/pipeline.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "optima/optima.h"

namespace optima {

namespace {

std::string resolvePath(const std::string& baseDir, const std::string& p) {
    if (p.empty() || baseDir.empty()) return p;
    if (p[0] == '/' || p[0] == '\\' || (p.size() >= 2 && p[1] == ':')) return p;
    if (baseDir.back() == '/' || baseDir.back() == '\\') return baseDir + p;
    return baseDir + "/" + p;
}

}  // namespace

PipelineRunResult runPipeline(const Json& spec, const std::string& baseDir) {
    PipelineRunResult res{};
    if (!spec.isObject()) {
        res.error = "pipeline specification must be a JSON object";
        return res;
    }
    const std::string empty;
    const std::string inputPath = resolvePath(baseDir, spec.getString("input", empty));
    if (inputPath.empty()) {
        res.error = "pipeline specification missing 'input' path";
        return res;
    }
    Mesh mesh;
    MeshLoadInfo info;
    MeshLoadOptions loadOpts;
    loadOpts.weldPositions = spec.getBool("weldOnLoad", false);
    if (!loadMeshFile(inputPath, loadOpts, mesh, info, res.error)) return res;
    return runPipeline(spec, mesh, info, baseDir);
}

PipelineRunResult runPipeline(const Json& spec, Mesh& mesh, MeshLoadInfo& loadInfo, const std::string& baseDir) {
    PipelineRunResult res{};
    if (!spec.isObject()) {
        res.error = "pipeline specification must be a JSON object";
        return res;
    }
    const std::string empty;
    const std::string inputPath = resolvePath(baseDir, spec.getString("input", empty));
    const Mesh original = mesh;
    Mesh& current = mesh;  // becomes the result
    MeshQuery origQuery;
    bool origQueryBuilt = false;
    auto ensureOrigQuery = [&]() {
        if (!origQueryBuilt) {
            origQuery.build(original);
            origQueryBuilt = true;
        }
    };

    auto loseTextures = [&]() {  // made for other coordinates
        if (loadInfo.appearance && loadInfo.appearance->removeTextures()) {
            loadInfo.warnings.push_back("the textures do not fit the new surface and are left out; transfer them with a bake stage");
        }
    };

    Json report = Json::object();
    if (!inputPath.empty()) report.set("input", Json::string(inputPath));
    report.set("queueImplementation", Json::string(optima_pq_implementation()));
    report.set("proofId", Json::string(optima_pq_proof_id()));
    report.set("inputVertices", Json::number_(double(original.vertexCount())));
    report.set("inputTriangles", Json::number_(double(original.triangleCount())));
    Json stageReports = Json::array();

    const Json* stages = spec.find("stages");
    if (stages && stages->isArray()) {
        for (const Json& st : stages->items) {
            if (!st.isObject()) continue;
            std::string type = st.getString("type", empty);
            Json sr = Json::object();
            sr.set("type", Json::string(type));

            if (type == "repair") {
                if (st.getBool("weld", true)) {
                    WeldSettings ws;
                    ws.distance = Real(st.getNumber("weldDistance", 0.0));
                    ws.onlyWithinMaterial = st.getBool("onlyWithinMaterial", false);
                    sr.set("weldedVertices", Json::number_(double(weldVertices(current, ws))));
                }
                if (st.getBool("removeTJunctions", false)) {
                    const auto tj = removeTJunctions(current, Real(st.getNumber("tJunctionDistance", 0.0)));
                    sr.set("splitEdges", Json::number_(double(tj.splitEdges)));
                    sr.set("skippedEdges", Json::number_(double(tj.skippedEdges)));
                }
                if (const double n = st.getNumber("interiorResolution", 0); n > 0) {
                    sr.set("interiorTriangles", Json::number_(double(removeInteriorTriangles(current, uint32_t(n)))));
                }
                if (st.getBool("fixOrientation", true)) {
                    auto orep = fixOrientation(current);
                    sr.set("components", Json::number_(double(orep.components)));
                    sr.set("flippedTriangles", Json::number_(double(orep.flippedTriangles)));
                }
                if (const double rays = st.getNumber("hiddenRays", 0); rays > 0) {
                    VisibilitySettings vs = loadInfo.appearance ? visibilityOf(*loadInfo.appearance) : VisibilitySettings{};
                    vs.rays = uint32_t(std::min(rays, 1e6));
                    sr.set("hiddenTriangles", Json::number_(double(removeHiddenTriangles(current, vs))));
                }
                if (st.getBool("computeNormals", true)) {
                    NormalSettings ns;
                    ns.hardAngleDegrees = Real(st.getNumber("hardAngleDegrees", 60.0));
                    computeNormals(current, ns);
                }
            } else if (type == "simplify") {
                SimplifySettings ss;
                if (st.find("triangleRatio")) {
                    ss.useTriangleRatio = true;
                    ss.triangleRatio = Real(st.getNumber("triangleRatio", 0.5));
                } else {
                    ss.useTriangleRatio = !st.find("triangleCount") && !st.find("maxDeviation") &&
                                          !st.find("onScreenSize");
                }
                if (st.find("triangleCount")) {
                    ss.useTriangleCount = true;
                    ss.triangleCount = uint32_t(st.getNumber("triangleCount", 0));
                }
                if (st.find("maxDeviation")) {
                    ss.useMaxDeviation = true;
                    ss.maxDeviation = Real(st.getNumber("maxDeviation", 0.0));
                }
                if (st.find("onScreenSize")) {
                    ss.useOnScreenSize = true;
                    ss.onScreenSize = uint32_t(st.getNumber("onScreenSize", 200));
                }
                ss.preserveBoundary = st.getBool("preserveBoundary", true);
                ss.keepCardArea = st.getBool("keepCardArea", true);
                ss.recomputeNormals = st.getBool("recomputeNormals", false);
                if (st.getString("deviationMode", empty) == "quadric") {
                    ss.deviationMode = DeviationMode::QuadricEstimate;
                }
                if (st.getString("placement", empty) == "original") {
                    ss.placement = Placement::OriginalVertices;
                }
                Mesh next;
                auto sres = simplify(current, next, ss);
                const SurfaceChange change = measureChange(current, next);
                Json changed = Json::object();
                changed.set("meanDistance", Json::number_(double(change.meanDistance)));
                changed.set("maxDistance", Json::number_(double(change.maxDistance)));
                changed.set("normalAngle", Json::number_(double(change.normalAngle)));
                if (change.textureSlip >= Real(0)) changed.set("textureSlip", Json::number_(double(change.textureSlip)));
                changed.set("area", Json::number_(double(change.area)));
                sr.set("change", std::move(changed));
                current = std::move(next);
                sr.set("trianglesBefore", Json::number_(double(sres.trianglesBefore)));
                sr.set("trianglesAfter", Json::number_(double(sres.trianglesAfter)));
                sr.set("collapses", Json::number_(double(sres.collapses)));
                sr.set("maxDeviation", Json::number_(double(sres.maxDeviation)));
                sr.set("queue", Json::string(sres.queueImplementation));
                sr.set("seconds", Json::number_(sres.seconds));
            } else if (type == "remesh") {
                loseTextures();
                RemeshSettings rs;
                if (st.find("onScreenSize")) {
                    rs.target = RemeshTarget::OnScreenSize;
                    rs.onScreenSize = uint32_t(st.getNumber("onScreenSize", 128));
                }
                if (st.find("maxDeviation")) {
                    rs.target = RemeshTarget::MaxDeviation;
                    rs.maxDeviation = Real(st.getNumber("maxDeviation", 0.0));
                }
                rs.voxelSize = Real(st.getNumber("voxelSize", 0.0));
                rs.geometricalAccuracy = Real(st.getNumber("geometricalAccuracy", 1.0));
                rs.maxTriangleCount = uint32_t(st.getNumber("maxTriangleCount", 0));
                rs.preserveMaterials = st.getBool("preserveMaterials", loadInfo.materials.size() > 1);
                std::string hf = st.getString("holeFilling", empty);
                if (hf == "none") rs.holeFilling = HoleFilling::None;
                else if (hf == "low") rs.holeFilling = HoleFilling::Low;
                else if (hf == "high") rs.holeFilling = HoleFilling::High;
                Mesh next;
                auto rres = remesh(current, next, rs);
                current = std::move(next);
                sr.set("voxelSize", Json::number_(double(rres.voxelSize)));
                sr.set("trianglesExtracted", Json::number_(double(rres.trianglesExtracted)));
                sr.set("trianglesAfter", Json::number_(double(rres.trianglesAfterReduction)));
                sr.set("sealedVoxels", Json::number_(double(rres.sealedVoxels)));
                sr.set("seconds", Json::number_(rres.seconds));
            } else if (type == "atlas") {
                loseTextures();
                AtlasSettings as;
                as.width = uint32_t(st.getNumber("width", 1024));
                as.height = uint32_t(st.getNumber("height", 1024));
                as.gutter = uint32_t(st.getNumber("gutter", 4));
                as.allowRotation = st.getBool("allowRotation", true);
                as.separateByMaterial = st.getBool("separateByMaterial", true);
                as.maxStretch = Real(st.getNumber("maxStretch", 0.0));
                std::string mode = st.getString("mode", empty);
                as.mode = (mode == "preserve") ? ChartMode::PreserveIslands : ChartMode::Regenerate;
                auto ares = generateAtlas(current, as);
                if (!ares.fits) {
                    res.error = "atlas: the charts do not fit; use a larger width and height or a smaller gutter";
                    return res;
                }
                sr.set("charts", Json::number_(double(ares.charts)));
                sr.set("fillRatio", Json::number_(double(ares.fillRatio)));
                sr.set("maxStretch", Json::number_(double(ares.maxStretch)));
                sr.set("meanStretch", Json::number_(double(ares.meanStretch)));
                sr.set("seconds", Json::number_(ares.seconds));
            } else if (type == "bake") {
                ensureOrigQuery();
                uint32_t w = uint32_t(st.getNumber("width", 512));
                uint32_t h = uint32_t(st.getNumber("height", 512));
                MappingSettings ms;
                ms.projection = (st.getString("projection", empty) == "raycast") ? ProjectionMode::Raycast
                                                                                 : ProjectionMode::ClosestPoint;
                ms.searchDistance = Real(st.getNumber("searchDistance", 0.0));
                MappingImage map(w, h);
                buildMappingImage(current, original, origQuery, ms, map);
                sr.set("mappedTexels", Json::number_(double(map.mappedCount())));

                BakeSettings bs;
                bs.dilation = uint32_t(st.getNumber("dilation", 4));
                bs.flipGreen = st.getBool("flipGreen", false);
                bs.outputSRGB = st.getBool("outputSRGB", true);

                std::string normalOut = resolvePath(baseDir, st.getString("normalOutput", empty));
                if (!normalOut.empty()) {
                    Image img;
                    if (bakeNormals(original, current, map, bs, img)) {
                        ImageSaveOptions iso;
                        std::string ierr;
                        if (!saveImageFile(normalOut, img, iso, &ierr)) {
                            res.error = ierr;
                            return res;
                        }
                        sr.set("normalOutput", Json::string(normalOut));
                    }
                }
                std::string aoOut = resolvePath(baseDir, st.getString("aoOutput", empty));
                if (!aoOut.empty()) {
                    Image img;
                    uint32_t rays = uint32_t(st.getNumber("aoRays", 32));
                    Real maxDist = Real(st.getNumber("aoDistance", 0.0));
                    if (bakeAmbientOcclusion(original, origQuery, map, rays, maxDist, bs, img)) {
                        ImageSaveOptions iso;
                        iso.forceChannels = 1;
                        std::string ierr;
                        if (!saveImageFile(aoOut, img, iso, &ierr)) {
                            res.error = ierr;
                            return res;
                        }
                        sr.set("aoOutput", Json::string(aoOut));
                    }
                }
                const std::string displacementOut = resolvePath(baseDir, st.getString("displacementOutput", empty));
                if (!displacementOut.empty()) {
                    std::string ext = std::filesystem::path(displacementOut).extension().string();
                    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
                    const bool exr = ext == ".exr";
                    if (!exr && ext != ".png") {
                        res.error = "bake: displacementOutput must be a .png or .exr file, the formats with 16 bits or more here";
                        return res;
                    }
                    Image img;
                    ImageSaveOptions iso;
                    iso.forceChannels = 1;
                    iso.halfFloats = false;
                    BakeSettings distances = bs;
                    distances.distances = exr;  // EXR holds the distances themselves
                    Real scale = Real(st.getNumber("displacementScale", 0.0));
                    if (!bakeDisplacement(original, current, map, distances, scale, img)) {
                        res.error = "bake: the displacement needs a mesh with UVs; add an atlas stage";
                        return res;
                    }
                    if (!saveImageFile(displacementOut, img, iso, &res.error)) return res;
                    sr.set("displacementOutput", Json::string(displacementOut));
                    sr.set("displacementScale", Json::number_(double(scale)));
                }
                std::string colorIn = resolvePath(baseDir, st.getString("colorInput", empty));
                const std::string opacityOut = resolvePath(baseDir, st.getString("opacityOutput", empty));
                if (!opacityOut.empty()) {
                    Image img, alpha;
                    ImageSaveOptions iso;
                    iso.forceChannels = 1;
                    ImageLoadOptions asStored;
                    asStored.forceChannels = 0;  // a grey image is the opacity itself
                    if (!colorIn.empty() && !loadImageFile(colorIn, alpha, asStored, &res.error)) return res;
                    if (!bakeOpacity(original, colorIn.empty() ? nullptr : &alpha, origQuery, current, w, h,
                                     ms.searchDistance, bs, img)) {
                        res.error = "bake: the opacity needs a mesh with UVs; add an atlas stage";
                        return res;
                    }
                    if (!saveImageFile(opacityOut, img, iso, &res.error)) return res;
                    sr.set("opacityOutput", Json::string(opacityOut));
                }
                std::string colorOut = resolvePath(baseDir, st.getString("colorOutput", empty));
                if (!colorIn.empty() && !colorOut.empty()) {
                    Image srcTex, dstTex;
                    ImageLoadOptions ilo;
                    std::string ierr;
                    if (!loadImageFile(colorIn, srcTex, ilo, &ierr)) {
                        res.error = ierr;
                        return res;
                    }
                    if (bakeColor(original, srcTex, map, bs, dstTex)) {
                        ImageSaveOptions iso;
                        std::string ierr2;
                        if (!saveImageFile(colorOut, dstTex, iso, &ierr2)) {
                            res.error = ierr2;
                            return res;
                        }
                        sr.set("colorOutput", Json::string(colorOut));
                    }
                }
            } else if (type == "lod") {
                const Json* levelsJson = st.find("levels");
                if (levelsJson && levelsJson->isArray()) {
                    std::vector<LodLevel> levels;
                    std::vector<std::string> outPaths;
                    for (const Json& lv : levelsJson->items) {
                        LodLevel ll;
                        ll.triangleRatio = Real(lv.getNumber("triangleRatio", 0.0));
                        ll.triangleCount = uint32_t(lv.getNumber("triangleCount", 0));
                        ll.maxDeviation = Real(lv.getNumber("maxDeviation", 0.0));
                        ll.onScreenSize = uint32_t(lv.getNumber("onScreenSize", 0));
                        levels.push_back(ll);
                        outPaths.push_back(resolvePath(baseDir, lv.getString("output", empty)));
                    }
                    SimplifySettings base;
                    base.keepCardArea = st.getBool("keepCardArea", true);
                    auto outs = buildLodChain(current, base, levels);
                    Json lvArr = Json::array();
                    for (size_t i = 0; i < outs.size(); ++i) {
                        Json lr = Json::object();
                        lr.set("triangles", Json::number_(double(outs[i].info.trianglesAfter)));
                        lr.set("maxDeviation", Json::number_(double(outs[i].info.maxDeviation)));
                        lr.set("seconds", Json::number_(outs[i].info.seconds));
                        if (!outPaths[i].empty()) {
                            MeshSaveOptions mso;
                            mso.materials = loadInfo.materials;
                            mso.appearance = loadInfo.appearance;
                            if (!saveMeshFile(outPaths[i], outs[i].mesh, mso, res.error)) return res;
                            lr.set("output", Json::string(outPaths[i]));
                        }
                        lvArr.push(std::move(lr));
                    }
                    sr.set("levels", std::move(lvArr));
                }
            } else {
                res.error = "unknown pipeline stage type: " + type;
                return res;
            }
            stageReports.push(std::move(sr));
        }
    }

    std::string outputPath = resolvePath(baseDir, spec.getString("output", empty));
    if (!outputPath.empty()) {
        MeshSaveOptions mso;
        mso.materials = loadInfo.materials;
        mso.appearance = loadInfo.appearance;
        if (!saveMeshFile(outputPath, current, mso, res.error)) return res;
        report.set("output", Json::string(outputPath));
    }

    report.set("outputVertices", Json::number_(double(current.vertexCount())));
    report.set("outputTriangles", Json::number_(double(current.triangleCount())));
    report.set("stages", std::move(stageReports));
    if (!loadInfo.warnings.empty()) {
        Json warnings = Json::array();
        for (const std::string& w : loadInfo.warnings) warnings.push(Json::string(w));
        report.set("warnings", std::move(warnings));
    }

    res.ok = true;
    res.reportJson = report.dump(2);
    return res;
}

PipelineRunResult runPipelineFile(const std::string& jsonPath) {
    PipelineRunResult res{};
    std::vector<uint8_t> bytes;
    if (!readFile(jsonPath, bytes, res.error)) return res;
    Json spec;
    if (!parseJson(reinterpret_cast<const char*>(bytes.data()), bytes.size(), spec, res.error)) return res;
    std::string baseDir;
    auto slash = jsonPath.find_last_of("/\\");
    if (slash != std::string::npos) baseDir = jsonPath.substr(0, slash);
    return runPipeline(spec, baseDir);
}

}  // namespace optima
