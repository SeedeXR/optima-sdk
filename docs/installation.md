# Installation

optima is one executable (`optima`) and one C++ library. It has no runtime dependencies beyond the
system's C and C++ libraries.

| Platform | State |
|---|---|
| macOS, Apple silicon | Tested on every change (macOS 15), and on macOS 27.2 |
| Linux x86_64 and arm64 | Tested on every change (Ubuntu 24.04), and on Debian 12 |
| Windows, x64 | Tested on every change (Windows Server 2022, Visual Studio 2022) |

Contents: [macOS](#macos) · [Linux](#linux) · [Windows](#windows) · [C++ library](#use-the-c-library)
· [Verified heap](#build-with-the-verified-heap) · [Build options](#build-options)
· [Troubleshooting](#troubleshooting)

## macOS

```bash
xcode-select --install          # compiler, if not installed yet
brew install cmake

git clone https://github.com/SeedeXR/optima-sdk.git
cd optima-sdk
scripts/build.sh
```

The script builds, runs the tests and writes `dist/optima-0.3.0-macos-arm64/`, plus a `.tar.gz` of
it. Install it for all users:

```bash
sudo cp -R dist/optima-0.3.0-macos-arm64/ /usr/local/
optima --version
man optima
```

If you downloaded a package instead of building it, macOS blocks the unsigned executable. Allow it
once with `xattr -d com.apple.quarantine <path>/bin/optima`.

## Linux

```bash
sudo apt-get install -y git cmake g++          # Debian, Ubuntu
sudo dnf install -y git cmake gcc-c++          # Fedora

git clone https://github.com/SeedeXR/optima-sdk.git
cd optima-sdk
scripts/build.sh
sudo cp -R dist/optima-0.3.0-linux-$(uname -m)/. /usr/local/
optima --version
```

Without administrator rights, copy to `~/.local` instead and make sure `~/.local/bin` is on your
`PATH`. Needs CMake 3.21 or newer and a C++20 compiler (GCC 12 and Clang 14 are tested). A package
runs on systems with the same or a newer C library than the one it was built on.

## Windows

1. Install [Visual Studio 2022](https://visualstudio.microsoft.com/) with the workload **Desktop
   development with C++**. It contains the compiler and CMake. Install
   [Git](https://git-scm.com/) too.
2. Open **Developer PowerShell for VS 2022** and run:

```powershell
git clone https://github.com/SeedeXR/optima-sdk.git
cd optima-sdk
powershell -ExecutionPolicy Bypass -File scripts\build.ps1
```

The result is `dist\optima-0.3.0-windows-amd64\` and a `.zip` of it. Copy it somewhere permanent and
add its `bin` folder to your `Path`:

```powershell
Copy-Item -Recurse dist\optima-0.3.0-windows-amd64 C:\optima
[Environment]::SetEnvironmentVariable("Path", [Environment]::GetEnvironmentVariable("Path", "User") + ";C:\optima\bin", "User")
# open a new terminal
optima --version
```

The executable contains the C++ runtime, so it runs without the Visual C++ redistributable. The
library is built the same way; link it into projects that use `/MT`. Windows has no `man` command:
the same text is in [`man/optima.1`](../man/optima.1), and `optima --help` lists all options.

## First run

```bash
optima info model.glb
optima simplify model.glb -o model_25.glb --ratio 0.25
```

Next: the guides for [Blender](blender.md), [Unity](unity.md) and [Unreal Engine](unreal.md).

## Use the C++ library

```cmake
find_package(optima 0.3 REQUIRED)
target_link_libraries(my_tool PRIVATE optima::optima)
```

Configure with `-DCMAKE_PREFIX_PATH=<where you copied the package>`.
[`tests/consumer/`](../tests/consumer/) is a complete example; it loads a mesh, reduces it and writes
the same bytes as the command-line tool.

To build optima inside your own project instead, use `add_subdirectory(optima-sdk)` and link `optima`.

Good to know:

- Linking optima adds `-ffp-contract=off` to your target. It keeps results identical on every
  platform.
- `uv` in a `Mesh` starts at the top-left of the image, as in glTF. The OBJ and PLY readers and writers
  convert.
- Functions report failure through their return value and an error string.

## Use it from Python, C# and C

The packages contain `liboptima_c` (`.dylib`, `.so`, `optima_c.dll` in `bin`), its C header
[`optima_c.h`](../include/optima/optima_c.h) and two bindings in `share/optima/bindings`. A mesh goes in as arrays or a
file, the stages of a [pipeline](../man/optima.1) change it, and it comes back as arrays or a file.

```python
import optima                                     # share/optima/bindings/optima.py: ctypes only, Python 3.8 or newer
mesh = optima.Mesh(positions, indices)            # flat or (x, y, z) per vertex; or optima.Mesh.load("high.glb")
mesh.set_attribute("uv", uvs, 2)
report = mesh.run({"stages": [{"type": "simplify", "triangleRatio": 0.1}]})
positions, indices, uvs = mesh.positions(), mesh.indices(), mesh.attribute("uv")
```

```csharp
using (var mesh = new Optima.Mesh(positions, indices)) {   // share/optima/bindings/Optima.cs
    mesh.SetAttribute("uv", uvs, 2);
    string report = mesh.Run("{\"stages\": [{\"type\": \"simplify\", \"triangleRatio\": 0.1}]}");
    float[] p = mesh.Positions(); uint[] i = mesh.Indices();
}
```

The Python binding finds the library next to itself, in the installed `lib` or `bin` folder, or in
`OPTIMA_C_LIBRARY`. It runs in the Python of Blender, Maya and Unreal Engine. The C# file works in .NET and in Unity,
with the library under `Assets/Plugins`. Vertices come back split where an attribute differs between the corners
that share them, as engines want them.

## Build with the verified heap

The simplifier can run on the priority queue that is proved correct in Lean 4. The output is the same;
simplification takes about 1.7 times as long. macOS and Linux only.

```bash
curl -sSf https://raw.githubusercontent.com/leanprover/elan/master/elan-init.sh | sh   # Lean's installer
scripts/build.sh --lean
```

This package contains the executable and `liboptima_c`, not the C++ library.

## Build options

| CMake option | Default | Effect |
|---|---|---|
| `OPTIMA_WITH_LEAN` | `AUTO` | Verified heap: `ON`, `OFF`, or when Lean is found |
| `OPTIMA_BUILD_CLI`, `OPTIMA_BUILD_TESTS`, `OPTIMA_BUILD_BENCHMARKS`, `OPTIMA_BUILD_C_LIBRARY` | `ON` | What to build |
| `OPTIMA_FP_CONTRACT` | `OFF` | `ON` is a few percent faster and gives up identical output |
| `OPTIMA_FBX_SDK` | empty | Folder of the Autodesk FBX SDK, see below |
| `OPTIMA_SANITIZERS` | `OFF` | `ASAN_UBSAN` or `TSAN` for development |

## FBX

The releases do not read or write FBX, because that needs the FBX SDK of Autodesk, which has a licence of its own and is
not part of optima. With the SDK installed (2020.3, free of charge from Autodesk), build optima yourself:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DOPTIMA_FBX_SDK="/Applications/Autodesk/FBX SDK/2020.3.9"
cmake --build build
```

All commands then take `.fbx` like any other format: all meshes of the scene in their places, normals, two sets of texture
coordinates, vertex colours, and materials with colour, roughness, metal, glow, transparency and their images, which are
kept inside the file. Left out: skeletons, animation, cameras and lights. Of a group of levels of detail, the finest is
read. FBX has no place for maps of roughness, metal and occlusion: optima writes the averages and says so. Vertex colours
are passed on unchanged; Blender stores them in sRGB by default and glTF in linear values, so choose **Linear** there when
they go from one to the other. FBX files contain the time of writing, so that two runs do not give the same bytes. Tested on macOS with files from
Blender 5.3 and Maya 2027; on Windows and Linux the build is prepared but not tested.

Whoever passes on a program built in this way has to include this notice of Autodesk:

> This software contains Autodesk® FBX® code developed by Autodesk, Inc. Copyright 2019 Autodesk, Inc. All rights,
> reserved. Such code is provided "as is" and Autodesk, Inc. disclaims any and all warranties, whether express or implied,
> including without limitation the implied warranties of merchantability, fitness for a particular purpose or
> non-infringement of third party rights. In no event shall Autodesk, Inc. be liable for any direct, indirect, incidental,
> special, exemplary, or consequential damages (including, but not limited to, procurement of substitute goods or services;
> loss of use, data, or profits; or business interruption) however caused and on any theory of liability, whether in
> contract, strict liability, or tort (including negligence or otherwise) arising in any way out of such code.

## Troubleshooting

| Message | Solution |
|---|---|
| `CMake 3.21 or higher is required` | Install a newer CMake: `pip install cmake`, or cmake.org |
| `OPTIMA_WITH_LEAN=ON but the Lean 4 toolchain was not found` | Install elan as above and open a new terminal |
| `Could not find a package configuration file provided by "optima"` | Set `CMAKE_PREFIX_PATH` to the package directory |
| `optima: command not found` | Add the `bin` directory to `PATH` and open a new terminal |
| `GLIBC_2.xx not found` | The package was built on a newer Linux: build from source |
