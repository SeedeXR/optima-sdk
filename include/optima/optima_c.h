/* optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
 * Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
 *
 * The C interface, for other languages: Python (bindings/python), C# and .NET (bindings/dotnet) and any with a foreign
 * function interface. A mesh is a handle; it is filled from arrays or a file, changed by the stages of a pipeline,
 * given as JSON exactly as in a pipeline file (see the manual, PIPELINE FILES), and read back as arrays or written to a
 * file. Functions that can fail return 0 on success and set a message that optima_last_error() returns, for the thread
 * that called them. Strings that optima returns are freed with optima_free. Every array comes with the number of its
 * elements, which must be what the mesh needs at that moment. Paths are given as the C library opens them: UTF-8 on
 * macOS and Linux, the code page of the system on Windows. A mesh may be read from several threads; changing it needs
 * the only reference. */
#ifndef OPTIMA_C_H
#define OPTIMA_C_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#  if defined(OPTIMA_C_BUILD)
#    define OPTIMA_C_API __declspec(dllexport)
#  else
#    define OPTIMA_C_API __declspec(dllimport)
#  endif
#else
#  define OPTIMA_C_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct optima_mesh optima_mesh;

/* The version, as "0.3.0". */
OPTIMA_C_API const char* optima_version(void);
/* What went wrong in the last call of this thread that failed, or an empty string. */
OPTIMA_C_API const char* optima_last_error(void);
OPTIMA_C_API void optima_free(void* memory);

/* A mesh of `vertex_count` positions (x, y, z each) and `index_count` / 3 triangles. NULL if an index is out of range. */
OPTIMA_C_API optima_mesh* optima_mesh_create(const float* positions, uint32_t vertex_count, const uint32_t* indices, uint32_t index_count);
/* A mesh from a file in any format optima reads, with its materials. NULL on failure. */
OPTIMA_C_API optima_mesh* optima_mesh_load(const char* path);
OPTIMA_C_API void optima_mesh_destroy(optima_mesh* mesh);
/* Writes the mesh with its materials; the extension decides the format. */
OPTIMA_C_API int optima_mesh_save(const optima_mesh* mesh, const char* path);

/* One value of `dimension` floats for each vertex given to optima_mesh_create: "normal" (3), "uv" and "uv1" (2), "color"
 * (4); `count` is dimension times that number. Stored per corner of each triangle, so that a later reduction can keep
 * seams. Only before the first optima_mesh_run, and not for loaded meshes, which bring their own. */
OPTIMA_C_API int optima_mesh_set_vertex_attribute(optima_mesh* mesh, const char* name, uint32_t dimension, const float* values, size_t count);
/* One material number per triangle, as the submeshes of an engine; numbers below the triangle count or 1024. */
OPTIMA_C_API int optima_mesh_set_materials(optima_mesh* mesh, const uint32_t* materials, size_t count);

/* Runs pipeline stages on the mesh: `stages_json` is an object with "stages" and optionally "output", as in a pipeline
 * file; "input" and "weldOnLoad" are not read. The mesh becomes the result; a JSON report is returned in `report`
 * (free it) if not NULL. Bake stages bake from the mesh as it was before the stages. */
OPTIMA_C_API int optima_mesh_run(optima_mesh* mesh, const char* stages_json, char** report);

/* The mesh as engines take it: vertices split where an attribute differs between the corners that share them. The
 * counts describe the arrays that the functions below fill, whose `count` must be 3 x vertices for positions, the index
 * count, dimension x vertices for an attribute and index count / 3 for materials. They change only when the mesh does. */
OPTIMA_C_API uint32_t optima_mesh_vertex_count(optima_mesh* mesh);
OPTIMA_C_API uint32_t optima_mesh_index_count(optima_mesh* mesh);
/* The dimension of a vertex attribute, 0 if the mesh has none of that name. */
OPTIMA_C_API uint32_t optima_mesh_attribute_dimension(optima_mesh* mesh, const char* name);
OPTIMA_C_API int optima_mesh_get_positions(optima_mesh* mesh, float* positions, size_t count);
OPTIMA_C_API int optima_mesh_get_indices(optima_mesh* mesh, uint32_t* indices, size_t count);
OPTIMA_C_API int optima_mesh_get_vertex_attribute(optima_mesh* mesh, const char* name, float* values, size_t count);
/* One material number per triangle; all 0 if the mesh has none. */
OPTIMA_C_API int optima_mesh_get_materials(optima_mesh* mesh, uint32_t* materials, size_t count);

#ifdef __cplusplus
}
#endif

#endif /* OPTIMA_C_H */
