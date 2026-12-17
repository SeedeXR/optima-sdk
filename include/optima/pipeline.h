// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <string>

#include "optima/io.h"

namespace optima {

struct PipelineRunResult {
    bool ok = false;
    std::string reportJson;
    std::string error;
};

/// Executes a declarative JSON pipeline specification from text (loaded from a file or memory).
/// Supported stage types: "repair", "simplify", "remesh", "atlas", "bake", "lod".
PipelineRunResult runPipeline(const Json& spec, const std::string& baseDir = "");
PipelineRunResult runPipelineFile(const std::string& jsonPath);

}  // namespace optima
