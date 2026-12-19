# Changelog

Format: Added, Changed, Fixed. Changes of output bytes are marked **bytes**.

## 0.3.0 (unreleased)

### Added

- Plugins for Blender, Unity and Unreal Engine in `plugins/`, each installed as its tool installs plugins and tested
  inside it, without and with its window, by `plugins/<tool>/tests/run.sh`; they replace the single-file helpers in
  `examples/`. Tested with Blender 5.3, Unity 6000.4.8f1 and Unreal Engine 5.9 on macOS.
  - Blender: an extension with a sidebar panel and Object menu entries for Reduce, LODs and Remesh, with an optional
    new UV layout and baked normal map. Runs in the background, one at a time, Esc stops them; results keep
    materials and their slots, UV maps, the colour attribute, smooth normals, parent and place, also under sheared,
    bone and constrained parents, and the sources are never changed.
  - Unity: the package `com.seedexr.optima`. Create LODs (a prefab with an LODGroup) and Reduce on any imported model,
    keeping normals, UVs, submeshes and materials; settings in Project Settings, the executable per user;
    cancellable, and quitting or reloading stops a run.
  - Unreal Engine: a plugin without C++. Generate LODs and Reduce into a new asset from the Content Browser, keeping
    material slots, UVs, normals, collision, sockets and lightmap settings; it turns Nanite off where LODs need it and
    says so, and checks everything before it changes a mesh.
- `bake <high> <low> -o <out>` combines all materials of a model into one set of textures for the UVs of another: colour,
  roughness, metal, occlusion, normals and glow, from tiled, turned and second-set textures of any size (`bakeMaterials`).
  A model with ten materials needs three draw calls instead of ten, or one if nothing in it is cut out or transparent.
- JPEG images can be read, baseline and progressive, with the pixels of the reference decoder (`bake --color-in`, `loadImage`).
  Not CMYK, 12 bits, or arithmetic coding. Progressive files without their fine passes are read without the smoothing
  that the reference decoder adds.
- `repair --remove-hidden <n>` removes the triangles that cannot be seen from outside, from any direction, as in an
  engine: glass and cut-outs hide nothing, one-sided faces only what is behind them. Parts that reach into each other and
  the insides of housings go; what shows through slits, grilles and windows and deep in pipes stays, as neighbours of what
  is seen try the same viewer. A detailed machine of 381,000 triangles lost 16% in 10 s with 128 rays, and renders
  through a window, a grille and a slit of 1 cm were the same to the pixel. It samples: a part seen only through a very
  small opening can still lose triangles (`removeHiddenTriangles`, pipelines: `hiddenRays`). Measured against 2,000
  renders: behind a hole of 1% of a wall's side, four times as deep as wide, 128 rays lose 13 visible triangles, 512 one
  and 2,048 none (in 16 times the time); kit-bashed parts, a room behind a window, housings with holes down to 3% and a
  tree with cut-out leaves lose none.
- OpenEXR images, read and written: 16- and 32-bit floats, uncompressed or ZIP, single-part scanline. `bake
  --displacement height.exr` holds the distances themselves, in the units of the model, as 32-bit floats, instead of
  16-bit steps of a scale; the other bakes can be written to `.exr` as well. Blender, Maya, Unity and Unreal read them,
  Unity and Unreal as HDR textures. A head reduced to 3% and displaced in Blender came as close to the original as with
  the PNG (mean distance 0.0063 down to 0.00048), without a scale to carry over.
- `merge <in> <in> ... -o <out>` joins several files into one, each with its materials, textures and images; colours and
  normals that a file lacks are white and computed (`appendModel`, `GltfAppearance::append`). With `atlas` and `bake -o`
  after it, a set of models becomes one mesh with one set of textures.
- `liboptima_c`, a shared library with a C interface (`optima_c.h`), and bindings for Python (`optima.py`, ctypes only)
  and C# (`Optima.cs`, .NET and Unity): meshes from arrays or files, pipeline stages on them, arrays or files back. Tested
  in the Python of Blender, Maya and Unreal Engine and in Unity.
- `occluder <in> -o <out>` makes a closed mesh of few triangles (256 by default) for occlusion culling that lies
  entirely inside the model, so it never hides what can be seen: from the voxels inside the model that touch none of
  its triangles, reduced, and checked triangle by triangle against the model as it is stored (`makeOccluder`). Suzanne
  gets one of 256 triangles that fills 47% of her inside in under a second; a box gets 12.
- `billboard <in> -o <out>` makes a stand-in for far away: crossed planes whose sides show the model as seen square to
  each, in colour with its cut-out, roughness, metal and normals, in one cut-out material (`bakeBillboards`). Each side
  is a quad of its own, so a back shows the back and is lit the right way. Rays pass through what materials cut out, so
  leaves keep their holes. The colour is darkened by how little sky each point sees, as a crown is within from the
  shadows of its leaves. A tree of 600 leaf cards seen from 25 m in Blender: the silhouettes overlap by 70 to 84% from
  five directions, and the colours differ by 6 to 9% (7 to 10% without the darkening). A quad across the middle, a side
  up and a side down, shows the model from above and below, where vertical planes show almost nothing (`--no-top`
  leaves it out): over 64 directions from above the horizon the tree's silhouette overlaps by 67% on average and 57% at
  worst, against 62% and 14% without it; a long body with thin fins seen from all round, drawn one-sided, 73% and 55%,
  against 61% and 12% with the side up alone.
- `billboard --cloud <n>` makes a billboard cloud (Decoret et al. 2003) instead: up to n planes that the triangles fit
  within a tolerance, found by their votes, each showing only its own triangles and all of a closed part it holds a
  tenth of, or half the largest share if that is less, on a quad for each side that can show something
  (`BillboardSettings::cloud`). The tolerance is chosen for the model unless given (`--tolerance`): of 0.5, 1, 2 and 4%
  of the diagonal the loosest whose triangles lie, by area, at most 15% further from their planes than at the best, so
  that solids get tight planes and foliage loose ones. Each plane goes through the middle of the triangles it takes, so
  flat faces lie on their planes. Gutters shrink only where the pictures would not fit otherwise. With images of 1536
  pixels, over 64 directions in masks of 128 pixels, drawn one-sided as engines draw them: a tree of 600 leaf cards
  overlaps its silhouette by 81% on average and 75% at worst with 48 planes (192 triangles), against 67% and 57% for
  crossed planes with the quad across and 82% for an impostor; a tree of 8,000 leaf cards 95%; a long body with thin
  fins 95% against 73% (83% at a fixed 2%); a cube 100%, a ball 94%, a single upright cylinder 99% (85% at 2%); a
  model of open shells 95% against 86% at 2%, above its impostor. It needs no shader; the tree takes about 2.5 times
  as long to bake as crossed planes, and a terrain of 2 million triangles 19 s with images of 64 pixels, as the search
  runs for four tolerances.
- `impostor <in> -o <out.glb>` makes an octahedral impostor: the model from 12 x 12 directions over the upper half of the
  sphere (`--sphere` for all of it), one frame each, laid out by octahedral mapping (`bakeImpostor`). Beside the quad and
  its colour go the normals in the model's own space, a 16-bit depth for parallax and a JSON file with the layout and
  the direction of every frame. `examples/impostor/view.py` shows it from any direction as a shader would, from the
  three nearest frames. The test tree seen from 12 random directions between frames: its silhouette overlaps the real
  one by 80% on average with the depth, 78% without, 75% from the nearest frame alone, and 90% at the frames; over 64
  directions in an independent check 82%, where billboards with the quad across reach 67% at the same image size, 1536
  pixels. The reference takes the three frames nearest by angle, each weighted by how much nearer it is than the
  fourth, so a frame comes and goes with weight 0 as the view turns, except where frames are equally near, as straight
  above. On a long body with thin fins, over 64 directions in the same independent check, its silhouette overlaps the
  real one by 92% instead of 90% on average and 77% instead of 69% at worst, against the three around the view in the
  grid, which the mapping stretches; the tree is unchanged.
- `buildClusterLod` makes a hierarchy of clusters for continuous level of detail, as Nanite draws (`clusters.h`): the
  model in clusters of at most 128 triangles and 128 vertices, then, level by level, groups of eight neighbouring
  clusters with their outer border locked reduced to half and split again, down to one cluster; clusters that eight
  groups could not reduce stay as they are. Each cluster carries its error, how far its surface lies from the model,
  and the sphere to judge it with, and the same for its parent; drawing each cluster whose error is small enough and
  whose parent's is not leaves no crack and nothing drawn twice, which the tests check on every cut of a bumpy ball, the
  same 10,000 units from the origin, a smooth ball, a wavy and a flat sheet and 400 small boxes. A ball of 1.6 million
  triangles takes 3.3 s on an Apple M4, 2.1 times its triangles in all levels; 48,000 separate boxes 1.8 s. No file
  format stores the hierarchy yet, so it is in the library only.
- A proof that `Quadric::error` in `double` is within $((1+u)^7-1)\,M \le 2^{-50} M$ of the exact error, $M$ the formula
  on absolute values, in the standard model of floating point and the engine's order of operations; two errors further
  apart than both bounds compare as the exact ones, as when the simplifier chooses between positions for one quadric
  (`proofs/Optima/Rounding/Proofs.lean`, five more audited theorems).
- `SimplifySettings::noFolds` refuses folds that build up over several collapses, comparing each triangle with the way it
  faced at the start, and never joins three locked vertices in a new triangle, which along a jagged locked border stands
  up and may be made by the part beyond as well. Off by default.

### Changed

- **bytes** Models of 400,000 triangles or more, reduced to a number or share of triangles, go in eight parts at once
  first, borders locked, to twice the target, and then as a whole (`SimplifySettings::inParts`). Three to four times
  faster on an Apple M4 (a terrain of 2 million triangles to 2%: 12.0 s to 2.8 s; scans, CAD and a relief of 1 to 10
  million triangles 3.2 to 5.7 times on ten cores), with the same or a smaller mean distance to the original, and 10 to
  30% more memory. The single largest distance can come out up to about 45% larger or smaller, from the other order of
  collapses, not at the borders. Leaf cards are taken out first; the rest goes in parts only when it still has 400,000
  triangles or more. The parts depend on the model alone, and their triangles keep the order of the input, so the bytes
  are the same everywhere.
  Small targets, where the locked borders would take most of the target, go the whole way at once. Thousands of small
  separate parts reduced to a few triangles each (2%) come out about 10% further from the original; at 10% they come out
  closer.
- **bytes** Normal maps use directions that are blended over the edges, as engines do, so coarse models show no facets.
  All bakes prefer a surface that faces the same way when both sides of a thin wall are near.
  The back of a sheet is no longer black, and parts that share a place in the image get the normals of the one that was mapped.
- **bytes** `remesh` treats cloth, leaves, bowls and other open parts that enclose nothing and stand alone on their own
  surface instead of in voxels, and gives them a back joined along the border. The two sides no longer cut each other (a
  cloth had 2,010 cuts in 1,328 triangles), and borders are up to ten times closer to the original. Parts whose gaps and
  holes the hole filling closes, that close a body, or that lie close to another stay in the voxels, as before.
  Holes of about 3 to 8 voxels across are filled less than before. Jagged borders now keep their teeth and need more
  triangles; a larger `geometricalAccuracy`, which allows more deviation, or a number of triangles limits that.
  A cloth of a million triangles takes 7 s instead of 1 s at 200 pixels, and half as long as before at 800.
- The native priority queue is faster, with the same order among equal costs. Reducing a million triangles to 10% takes
  about a sixth less time on an Apple M4 and 2 to 4% less with GCC on Linux; small models take as long as before.
- Ambient-occlusion bakes take a third to almost half less time, without the files, and give the same images
  (`OcclusionQuery`).
- Appending meshes again and again takes time in proportion to what is appended, not to its square (`Mesh::append`):
  each call reserved exactly the new size, so every one copied all before it.

### Fixed

- `repair --remove-hidden` lost triangles of small separate parts seen only through a slit or grille, as spreading went
  only to joined triangles: of 378,000 rays through a 1 cm slit into a room of 600 small cubes, 920 met something else
  afterwards. Unseen triangles now try lines through the openings that nearby parts are seen through, from the side
  they are on; in that room none is lost. A model of a million triangles comes out the same in the same time; a closed
  box of 2 million triangles with 20,000 small parts inside takes about 10% longer. After the nearby part's viewer itself
  they aim through where its line of sight leaves the bounding box, where an opening in a face of the box lies: in a box
  of 300 x 300 quads per face with 3,000 cubes of 8 mm near its walls, 1,149 of 679,000 rays through a 7 mm slit met
  something else, now none. Last they aim through the openings themselves: where the lines of sight of parts seen
  from inside pass closest to the model, the rim of the hole, if within 2% of the diagonal; each part votes once for a
  place, and of places with as many votes those passed closest come first. A part far from any other part seen
  through an opening is found too, also when something stands beyond the wall with the hole or small balls float
  around. Triangles that can only be seen from behind stay, such as faces turned away from the only opening, so that
  models with faces wound the wrong way never lose visible ones.
- `repair --remove-hidden` removed a leaf that crosses a trunk with only its tip outside, as all the points it was tried
  from lay inside. The corners of what is still unseen are tried last, with up to 16 rays each way, and nothing spreads
  from them: a model of a million triangles comes out the same. Where most is hidden the sampling takes up to an eighth
  more at 128 rays, a quarter more at 32 and twice as long at 8. Small triangles that touch a wall with one corner and
  lie within about 5 degrees of it can now stay, and a tip that sticks out less than a ten-thousandth of the model's size
  is still lost.

- glTF primitives that share their vertices, as those that optima writes, each took all of them: a file with ten
  materials was read with ten times its vertices (3,315,100 for 331,510) until welded. Now each takes those it uses.

## 0.2.0 (2026-12-17)

The first version to use: 0.1.0 tears the textures of reduced models. Most outputs differ from it.

### Added

- FBX files, read and written with materials and images, in builds with the FBX SDK of Autodesk (`OPTIMA_FBX_SDK`). The
  releases do not contain it.
- **bytes** Leaves and other small open parts (64 or more of at most 8 triangles) are kept or dropped whole, evenly spread,
  and enlarged to the area of all; trunk and branches get their share of the triangles. A tree at 10% used to keep a
  fifth of its leaf area, in halves, and 6 of 1,920 triangles of its trunk. Panes, tiles, letters and decals, which lie
  like their neighbours, keep their size. `--no-cards` turns it off (pipelines: `keepCardArea`).
- `simplify` and `lod` print what changed: distance both ways, shading normals, slip of the texture and the area left
  (`measureChange`, and `change` in the reports of pipelines). Distance alone misses a torn texture or a tree without leaves.
- Materials of glTF files keep everything: colours, textures, images, samplers, two-sidedness, transparency and extensions,
  byte for byte, and the second set of texture coordinates (`GltfAppearance`). Only names used to survive, so reduced
  models came out grey. `atlas` and `remesh` leave the images out, with a note, because they do not fit new coordinates,
  and with them the glow, coat or metal that only a texture kept in check.
- `VERSION` is the one place that states the version. Builds, packages, exported files and releases read it;
  `scripts/version.py <new>` changes it everywhere, and CI checks that nothing disagrees.
- `bake --displacement` writes the distance to the original as 16-bit grey and reports its scale;
  `bake --opacity` composites all layers above the surface; `bake --projection raycast`. The same in pipelines.

### Changed

- **bytes** The simplifier judges what a collapse does to texture, normals and colours, not how much they differ between
  two vertices. At equal triangle count, on five models: 22% less mean distance to the original, 10 to 25 times less
  slip of the texture, half the error of normals, and a quarter to a third of the vertices in an engine. Texture seams
  are held lightly, because models are full of them: at 10% they drift by up to 0.4% of the size of their island, at 1%
  by up to 3%. A textured model of a million triangles takes about 6% longer than with v0.1.0.
- **bytes** Normals that come with a model are kept (`recomputeNormals` is now false by default), so shallow edges stay
  sharp. Steps of less than ten degrees, as on dense models shaded flat, become smooth. Corners and models without normals
  get computed ones.
- **bytes** `--symmetry` keeps symmetric models exactly symmetric: no vertex is left without its mirrored partner (v0.1.0:
  23 to 59 on a head of 251,904 triangles). Locks, original positions and edges beside the mirror plane are
  respected. `SimplifyResult::symmetryKept` and a note say when the model was not symmetric enough.
  Where only part of a model is symmetric, single pairs give up their symmetry when keeping it would cost clearly more
  shape; on a fully symmetric model only when it would cost a limb. Over 105 generated models the mean distance to the
  original is 0 to 7% above that of a reduction without `--symmetry` on average; before, models with attached sheets
  lost whole limbs (6 times the distance). Weights and attributes of either side count for both, and once symmetry is
  given up, the partners of locked vertices are free.
- **bytes** Ambient-occlusion maps are written as one grey channel, a quarter of the memory once loaded.
- **bytes** Ray projection (pipelines: `"projection": "raycast"`) takes the nearest surface along the normal that
  faces the same way. It took the first one met from outside, which could be another layer.
- **bytes** `--symmetry` finds the mirror plane also when a part or a bump on one side moves the bounding box.
  It prefers the plane in which a texture seam lies, and pairs the split vertices along it side by side.
- The tables of the simplifier are flat arrays: about a third less time on macOS and 45 to 48% less on Linux, and 7 to
  20% less memory, for models without attributes.
- Removed from `optima/platform.h`, where nothing used them: `FileView`, `adviseHugePages`, `allocateAligned`,
  `freeAligned` and `ThreadPool::parallelIndex`.
- **bytes** New UV charts are relaxed as rigidly as possible and joined with their neighbours. On five test models there
  are 7 to 15 times fewer charts and about half the length of seams, so engines split fewer vertices and bakes show
  fewer edges. The mean stretch falls to a quarter or less, and 8 to 90% more of the texture is used. It takes longer:
  0.17 s for 50,000 triangles, 1 s for 250,000.
- **bytes** Atlases with 257 to 2,048 charts are packed as tightly as smaller ones; they used to go on shelves and fill a
  third less. Existing islands can end up in other places than before, packed as tightly.

### Fixed

- Parts of a glTF file without a material get the plain one, not the first of the file.
- Parts of a glTF file without vertex colours are white beside parts that have some; they used to turn black.
- `simplify` no longer prints `maxDev=0` when it did not measure the deviation.
- The `remesh` stage of pipelines keeps several materials by default, as the command does.
- Reports of pipelines list the warnings of the reader, such as images that are missing.
- Naming a pipe instead of a file is an error; it used to wait for ever.
- Files are read and written correctly when the program around the library has set a locale with a decimal comma. OBJ and
  glTF could not be read there.
- An ASCII STL file is read to its end also when it holds coordinates below 1e-38 (macOS).
- **bytes** Text files (OBJ, ASCII PLY and STL) are written with nine digits instead of seven, so that every coordinate comes
  back exactly. Two thirds of them used to change in the last digits.
- **bytes** Textures, vertex colours and normals stay where they are on the surface when the simplifier moves vertices.
  They used to keep their old values, so every texture on a reduced model was torn: on a flat panel at 10% by up to 7% of
  its width. v0.1.0 has this defect; only models that get new UVs and baked maps were not affected.
- **bytes** The result no longer depends on the unit of the model. In metres, attributes outweighed the shape, and the
  error was up to twice that of the same model in millimetres.
- **bytes** Remeshed surfaces lie on the original, not a quarter of a voxel outside of it. On six models the mean distance
  falls to a third and volumes no longer grow by 2 to 11%; the number of triangles falls on most models and can double on
  some. The reduction after it works to 0.15 voxels (`geometricalAccuracy` 1) instead of 0.5, unless `maxTriangleCount` is
  set, and looks from both sides, so rims and tips stay. `DeviationMode::ExactAndEstimate`, made for the inflated surface,
  is gone.
- Locked vertices vanished when a collapse removed their last triangle: in small parts, near open borders with
  `preserveBoundary` off, and at very low ratios. They now always stay.
- Rays parallel to an axis missed flat, axis-aligned faces when they passed exactly through a vertex or an edge, and
  a few slanted rays through vertices were lost to rounding. This could leave holes in raycast bakes of
  buildings and machine parts.
- Rays missed triangles smaller than about a tenth of a millimetre in a model in metres, whatever the size of the
  model. The limit now follows the triangle.
- glTF buffers with encoded characters in their name, such as `my%20mesh.bin`, are found.
- **bytes** New charts never cover themselves. Up to 0.4% of the covered texels belonged to two places on the surface,
  and every bake was wrong there.
- **bytes** Rays no longer slip between neighbouring triangles. Aimed at a vertex from far away, up to 8%
  used to.
- **bytes** Thin fins, wings and blades no longer vanish in one step when few triangles are left. The tip could slide to the
  root inside the plane of the fin at hardly any cost; a collapse now also pays for the surface that it takes away.
  When almost nothing else is left to remove, they still go.

## 0.1.0 (2026-12-17)

First release: simplification, remeshing, atlases, bakes, LOD chains, JSON pipelines, OBJ, PLY, STL,
glTF and GLB, and a priority queue verified in Lean 4.

### Added

- `cmake --install` and the CMake package `optima::optima`.
- Manual page, installation guide, and guides with tested helpers for Blender, Unity and Unreal Engine.
- `scripts/build.sh`, `scripts/build.ps1`, `scripts/verify.sh`; workflows for tests, proofs and releases.
- `optima repair --t-junctions`: closes cracks where a vertex lies on another triangle's edge.
- `optima repair --remove-interior`: removes connected parts that cannot be reached from outside.
- `optima bake --flip-green` for Unreal Engine and other DirectX-style tools.
- A note when `simplify` or `lod` cannot reach its target.
- Tests for the command line, damaged files, the installed package, and output hashes on every platform.

### Changed

- The command line refuses unknown options, malformed numbers, ratios outside (0, 1], unknown file
  extensions and stray arguments. They used to be ignored, so `--raito 0.1` wrote a wrong file.
- `atlas` (CLI and pipelines) fails when the charts do not fit (`AtlasResult::fits`); `bake` says when the low mesh has no UVs.
- `weldPositions` (pipeline: `weldOnLoad`) works for every mesh format, not only glTF, GLB and STL.

### Fixed

- **bytes** Texture coordinates of OBJ and PLY files: V is converted, so baked textures are no longer
  upside down and OBJ to glTF conversion no longer mirrors textures.
- **bytes** Normal maps have green pointing up by default, as documented. They were inverted.
- **bytes** Remeshing with GCC on x86_64 gave a different mesh than every other build.
- **bytes** The simplifier reused edge ids that other vertices still listed, so it could merge vertices
  that are not neighbours and lose valid edges. Closed meshes could change topology, and detailed meshes
  stopped far above low targets.
- **bytes** `--max-deviation` (exact mode) now also holds from the original to the result. It was measured
  from the result only, so vanished relief went unnoticed: up to 7.5 times the limit in the test. Results
  keep more triangles where that relief is.
- **bytes** Simplifying flat areas took time growing faster than the square of their size and made fans of slivers. They now
  coarsen evenly: 80,000 flat triangles take 0.1 s instead of 12 s, and no sliver under 5 degrees remains
  (36% before).
- **bytes** `--symmetry` no longer pulls vertices on the mirror plane to one side, and a deviation limit is
  measured for both halves together.
- **bytes** Remeshed surfaces could contain edges with four triangles, where voxels touched along an edge
  only. The parts now get separate vertices there, so every edge has exactly two and no gap is filled.
- **bytes** Remeshing at default settings cut corners off a quarter of plain boxes, because its error
  check was an average. It now measures the distance as well and takes up to twice as long.
- **bytes** Remeshing could lose a flat side that fell exactly on a voxel plane and return a hollow
  model: 70 of 200 plain boxes had 1 to 11% of their volume.
- **bytes** Mirrored glTF nodes (negative scale) were loaded inside out, normals included.
- Damaged PLY, glTF, PNG and TGA files could crash the reader or make it allocate many gigabytes.
- Large PNG files decoded in quadratic time with libc++.
- A full disk while writing a file is reported.
