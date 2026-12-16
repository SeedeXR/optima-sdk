# Builds, tests and packages optima on Windows (macOS, Linux: scripts/build.sh).
#
#   powershell -ExecutionPolicy Bypass -File scripts\build.ps1
#
# Result: dist\optima-<version>-windows-<arch>\ and the same as .zip
# Needs:  Visual Studio 2022 with "Desktop development with C++" (it includes CMake).
$ErrorActionPreference = "Stop"
Set-Location (Join-Path $PSScriptRoot "..")

function Invoke-Checked {
    $command, [string[]]$arguments = $args  # typed: splatting a lone string passes its letters
    & $command @arguments
    if ($LASTEXITCODE -ne 0) { throw "$command failed with exit code $LASTEXITCODE" }
}

$version = [regex]::Match((Get-Content CMakeLists.txt -Raw), 'project\(optima VERSION ([0-9.]+)').Groups[1].Value
$name = "optima-$version-windows-$($env:PROCESSOR_ARCHITECTURE.ToLower())"
$build = "build-package"

foreach ($old in $build, "dist/$name", "dist/$name.zip") {
    if (Test-Path $old) { Remove-Item -Recurse -Force $old }
}
# The static runtime makes optima.exe run on machines without the Visual C++ redistributable.
Invoke-Checked cmake -S . -B $build "-DOPTIMA_WITH_LEAN=OFF" "-DOPTIMA_BUILD_BENCHMARKS=OFF" "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded"
Invoke-Checked cmake --build $build --config Release --parallel
Invoke-Checked ctest --test-dir $build -C Release --output-on-failure
Invoke-Checked cmake --install $build --config Release --prefix "dist/$name"
Compress-Archive -Path "dist/$name" -DestinationPath "dist/$name.zip"

Invoke-Checked "dist/$name/bin/optima.exe" --version
Write-Output "package: dist/$name.zip"
