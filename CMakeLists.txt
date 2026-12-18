cmake_minimum_required(VERSION 3.21)
file(STRINGS VERSION OPTIMA_VERSION LIMIT_COUNT 1)  # the one place that states the version
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS VERSION)
project(optima VERSION ${OPTIMA_VERSION} LANGUAGES C CXX)

file(STRINGS include/optima/optima.h OPTIMA_HEADER_VERSION REGEX "return \"[0-9.]+\"")
if(NOT OPTIMA_HEADER_VERSION MATCHES "\"${PROJECT_VERSION}\"")
    message(FATAL_ERROR "include/optima/optima.h does not state version ${PROJECT_VERSION}: run scripts/version.py ${PROJECT_VERSION}")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(OPTIMA_WITH_LEAN "AUTO" CACHE STRING "Link the Lean 4 verified priority queue (AUTO, ON, OFF)")
set_property(CACHE OPTIMA_WITH_LEAN PROPERTY STRINGS AUTO ON OFF)
option(OPTIMA_BUILD_TESTS "Build the test suite" ON)
option(OPTIMA_BUILD_BENCHMARKS "Build the benchmark harness" ON)
option(OPTIMA_BUILD_CLI "Build the optima CLI" ON)
set(OPTIMA_FBX_SDK "" CACHE PATH "Folder of the Autodesk FBX SDK 2020, for reading and writing .fbx. It has a licence of its own and is not part of optima")
option(OPTIMA_FP_CONTRACT "Fuse multiply-add pairs into FMA where the target has it (ON). OFF, the default, keeps floating-point results independent of compiler and platform" OFF)
set(OPTIMA_SANITIZERS "OFF" CACHE STRING "Enable sanitizers (OFF, ASAN_UBSAN, TSAN)")
set_property(CACHE OPTIMA_SANITIZERS PROPERTY STRINGS OFF ASAN_UBSAN TSAN)

find_package(Threads REQUIRED)

# ---------------------------------------------------------------- Lean 4 core integration
#
# The verified core (core/) is linked with a platform-specific strategy: static archives
# against the system libc++ on macOS, and a symbol-localized static bundle on Linux (see
# below). Both are verified configurations. Every other platform and every
# cross-compilation uses the native C++ backend, as does any Linux toolchain without
# binutils' objcopy.

set(OPTIMA_USE_LEAN OFF)
set(OPTIMA_LEAN_BLOCKER "")
if(NOT OPTIMA_WITH_LEAN STREQUAL "OFF")
    if(CMAKE_CROSSCOMPILING)
        set(OPTIMA_LEAN_BLOCKER "cross-compiling")
    elseif(NOT APPLE AND NOT UNIX)
        set(OPTIMA_LEAN_BLOCKER "the Lean-verified core is supported on macOS and Linux only")
    elseif(UNIX AND NOT APPLE AND NOT CMAKE_OBJCOPY)
        set(OPTIMA_LEAN_BLOCKER "objcopy from binutils is required to bundle the Lean runtime")
    endif()
    if(OPTIMA_LEAN_BLOCKER)
        message(STATUS "optima: Lean 4 verified heap disabled (${OPTIMA_LEAN_BLOCKER})")
    else()
        find_program(LAKE_EXECUTABLE lake HINTS "$ENV{HOME}/.elan/bin")
        find_program(LEAN_EXECUTABLE lean HINTS "$ENV{HOME}/.elan/bin")
        if(LAKE_EXECUTABLE AND LEAN_EXECUTABLE)
            execute_process(
                COMMAND "${LEAN_EXECUTABLE}" --print-prefix
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/core"
                OUTPUT_VARIABLE LEAN_PREFIX
                OUTPUT_STRIP_TRAILING_WHITESPACE
                RESULT_VARIABLE LEAN_PREFIX_RC
            )
            execute_process(
                COMMAND "${LEAN_EXECUTABLE}" --version
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/core"
                OUTPUT_VARIABLE LEAN_VERSION_RAW
                OUTPUT_STRIP_TRAILING_WHITESPACE
            )
            if(LEAN_PREFIX_RC EQUAL 0 AND EXISTS "${LEAN_PREFIX}/include/lean/lean.h"
               AND EXISTS "${LEAN_PREFIX}/lib/lean/libleanrt.a")
                set(OPTIMA_USE_LEAN ON)
                string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" LEAN_VER_NUM "${LEAN_VERSION_RAW}")
                if(NOT LEAN_VER_NUM)
                    set(LEAN_VER_NUM "4")
                endif()
                set(OPTIMA_PROOF_ID "lean-${LEAN_VER_NUM}")
                message(STATUS "optima: Lean 4 verified heap ENABLED (${OPTIMA_PROOF_ID}, prefix=${LEAN_PREFIX})")
            endif()
        endif()
    endif()
    if(OPTIMA_WITH_LEAN STREQUAL "ON" AND NOT OPTIMA_USE_LEAN)
        if(OPTIMA_LEAN_BLOCKER)
            message(FATAL_ERROR "OPTIMA_WITH_LEAN=ON but ${OPTIMA_LEAN_BLOCKER}")
        else()
            message(FATAL_ERROR "OPTIMA_WITH_LEAN=ON but the Lean 4 toolchain was not found or cannot be linked here")
        endif()
    endif()
endif()
if(NOT OPTIMA_USE_LEAN)
    message(STATUS "optima: using native C++ priority queue backend")
endif()

# ---------------------------------------------------------------- Core library

set(OPTIMA_SOURCES
    src/verified.cpp
    src/math.cpp
    src/fpmath.cpp
    src/platform.cpp
    src/mesh.cpp
    src/spatial.cpp
    src/image.cpp
    src/exr.cpp
    src/jpeg.cpp
    src/materials.cpp
    src/io.cpp
    src/simplify.cpp
    src/remesh.cpp
    src/atlas.cpp
    src/cards.cpp
    src/unwrap.cpp
    src/bake.cpp
    src/report.cpp
    src/pipeline.cpp
)

add_library(optima STATIC ${OPTIMA_SOURCES})
target_include_directories(optima PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:include>")
target_compile_features(optima PUBLIC cxx_std_20)
target_link_libraries(optima PUBLIC Threads::Threads)
if(OPTIMA_FBX_SDK)
    # Static where there is a choice, so that the programs run without the SDK. On Windows for the same runtime.
    set(optima_fbx_runtime md)
    if(CMAKE_MSVC_RUNTIME_LIBRARY AND NOT CMAKE_MSVC_RUNTIME_LIBRARY MATCHES "DLL")
        set(optima_fbx_runtime mt)
    endif()
    set(optima_fbx_folders PATHS "${OPTIMA_FBX_SDK}" NO_DEFAULT_PATH NO_CACHE REQUIRED PATH_SUFFIXES
        lib/clang/release lib/release lib/gcc/x64/release lib/gcc4/x64/release lib/x64/release
        lib/vs2022/x64/release lib/vs2019/x64/release lib/vs2017/x64/release)
    find_library(OPTIMA_FBX_LIBRARY NAMES libfbxsdk-${optima_fbx_runtime}.lib libfbxsdk.a fbxsdk ${optima_fbx_folders})
    target_sources(optima PRIVATE src/fbx.cpp)
    target_include_directories(optima SYSTEM PRIVATE "${OPTIMA_FBX_SDK}/include")
    target_compile_definitions(optima PRIVATE OPTIMA_WITH_FBX=1)
    target_link_libraries(optima PUBLIC "${OPTIMA_FBX_LIBRARY}")
    if(APPLE)
        target_link_libraries(optima PUBLIC "-framework CoreFoundation" "-framework SystemConfiguration" xml2 z iconv)
    elseif(UNIX)
        target_link_libraries(optima PUBLIC xml2 z)
    elseif(WIN32)
        find_library(OPTIMA_FBX_XML NAMES libxml2-${optima_fbx_runtime}.lib ${optima_fbx_folders})
        find_library(OPTIMA_FBX_ZIP NAMES zlib-${optima_fbx_runtime}.lib ${optima_fbx_folders})
        target_link_libraries(optima PUBLIC "${OPTIMA_FBX_XML}" "${OPTIMA_FBX_ZIP}")
    endif()
    message(STATUS "optima: FBX with ${OPTIMA_FBX_LIBRARY}")
endif()
# So that the static library can go into a plug-in (.so, .dylib).
set_target_properties(optima PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(optima PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(optima PRIVATE _CRT_SECURE_NO_WARNINGS)  # sscanf_s is not portable
else()
    target_compile_options(optima PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Reproducible floating point. A fused multiply-add rounds once where separate operations round
# twice, and which pairs a compiler fuses is its own decision: with contraction allowed, the same
# sources gave different outputs from GCC and Clang and from Clang on macOS and Linux. Fused
# instructions are only measurably faster in remeshing and baking (see
# docs/results/reproducibility.md), so contraction is off unless OPTIMA_FP_CONTRACT=ON.
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag(-ffp-contract=off OPTIMA_HAS_FP_CONTRACT_FLAG)
if(OPTIMA_FP_CONTRACT)
    message(STATUS "optima: floating-point contraction enabled (outputs depend on the compiler)")
else()
    if(OPTIMA_HAS_FP_CONTRACT_FLAG)
        target_compile_options(optima PUBLIC -ffp-contract=off)
    elseif(NOT MSVC)
        message(STATUS "optima: the compiler has no -ffp-contract=off; outputs may depend on it")
    endif()
endif()
target_compile_definitions(optima PUBLIC OPTIMA_FP_CONTRACT_ON=$<BOOL:${OPTIMA_FP_CONTRACT}>)

if(WIN32)
    target_link_libraries(optima PUBLIC psapi)
elseif(UNIX AND NOT APPLE)
    target_link_libraries(optima PUBLIC dl m)
endif()

# Optional sanitizers (applied to C++ code only; Lean C runtime is prebuilt).
if(OPTIMA_SANITIZERS STREQUAL "ASAN_UBSAN" AND NOT MSVC)
    set(OPTIMA_SAN_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_compile_options(optima PUBLIC ${OPTIMA_SAN_FLAGS})
    target_link_options(optima PUBLIC ${OPTIMA_SAN_FLAGS})
elseif(OPTIMA_SANITIZERS STREQUAL "TSAN" AND NOT MSVC)
    set(OPTIMA_SAN_FLAGS -fsanitize=thread -fno-omit-frame-pointer)
    target_compile_options(optima PUBLIC ${OPTIMA_SAN_FLAGS})
    target_link_options(optima PUBLIC ${OPTIMA_SAN_FLAGS})
endif()

if(OPTIMA_USE_LEAN)
    set(LEAN_CORE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/core")
    set(LEAN_IR_DIR "${LEAN_CORE_DIR}/.lake/build/ir/Optima/Core")
    set(LEAN_HEAP_C "${LEAN_IR_DIR}/Heap.c")
    set(LEAN_API_C  "${LEAN_IR_DIR}/Api.c")

    add_custom_command(
        OUTPUT "${LEAN_HEAP_C}" "${LEAN_API_C}"
        COMMAND "${LAKE_EXECUTABLE}" build OptimaCore
        WORKING_DIRECTORY "${LEAN_CORE_DIR}"
        DEPENDS
            "${LEAN_CORE_DIR}/Optima/Core/Heap.lean"
            "${LEAN_CORE_DIR}/Optima/Core/Api.lean"
            "${LEAN_CORE_DIR}/lakefile.lean"
        COMMENT "Generating C IR from verified Lean 4 core (OptimaCore)"
        VERBATIM
    )

    # OptimaCore imports only Lean's Init library (no Std, Lean compiler, or Lake),
    # so linking only libInit + libleanrt + libcadical (referenced by libleanrt)
    # + libuv + libgmp avoids pulling in the 200+ MiB Lean compiler archive.
    set(LEAN_ARCHIVE_NAMES libInit.a libleanrt.a libcadical.a)
    set(LEAN_LINK_LIBS "")
    foreach(ar ${LEAN_ARCHIVE_NAMES})
        if(EXISTS "${LEAN_PREFIX}/lib/lean/${ar}")
            list(APPEND LEAN_LINK_LIBS "${LEAN_PREFIX}/lib/lean/${ar}")
        endif()
    endforeach()
    foreach(ar libuv.a libgmp.a)
        if(EXISTS "${LEAN_PREFIX}/lib/${ar}")
            list(APPEND LEAN_LINK_LIBS "${LEAN_PREFIX}/lib/${ar}")
        endif()
    endforeach()

    if(APPLE)
        add_library(optima_lean_core STATIC "${LEAN_HEAP_C}" "${LEAN_API_C}")
        target_include_directories(optima_lean_core PRIVATE "${LEAN_PREFIX}/include")
        target_compile_definitions(optima_lean_core PRIVATE NDEBUG)
        target_compile_options(optima_lean_core PRIVATE -O2 -w)
        target_link_libraries(optima PUBLIC optima_lean_core ${LEAN_LINK_LIBS})
    elseif(UNIX)
        # On Linux, Lean's prebuilt archives are compiled against LLVM libc++/libc++abi and
        # reach their thread-local state with local-exec TLS offsets. Merge the Lean C IR
        # and the runtime archives into a single relocatable object and make every symbol
        # local except the C ABI used by src/verified.cpp. The private libc++ then cannot
        # collide with the caller's libstdc++ (one Itanium ABI per process), and the TLS
        # offsets are resolved by the final link of each executable. Consequently the
        # verified core must be linked into an executable, never re-embedded in a shared
        # library, on Linux.
        foreach(dir "${LEAN_PREFIX}/lib" "${LEAN_PREFIX}/lib/lean" "${LEAN_PREFIX}/lib/libc")
            foreach(ar libc++.a libc++abi.a)
                if(EXISTS "${dir}/${ar}")
                    list(APPEND LEAN_LINK_LIBS "${dir}/${ar}")
                endif()
            endforeach()
        endforeach()

        add_library(optima_lean_objects OBJECT "${LEAN_HEAP_C}" "${LEAN_API_C}")
        target_include_directories(optima_lean_objects PRIVATE "${LEAN_PREFIX}/include")
        target_compile_definitions(optima_lean_objects PRIVATE NDEBUG)
        target_compile_options(optima_lean_objects PRIVATE -O2 -w)

        set(LEAN_BUNDLE_DIR "${CMAKE_CURRENT_BINARY_DIR}/lean_core")
        set(LEAN_KEEP_SYMBOLS "${LEAN_BUNDLE_DIR}/keep_global_symbols.txt")
        file(WRITE "${LEAN_KEEP_SYMBOLS}"
"optima_heap_create\n"
"optima_heap_push\n"
"optima_heap_pop\n"
"optima_heap_size\n"
"optima_heap_top_key\n"
"optima_heap_top_id\n"
"optima_heap_top_ver\n"
"initialize_optima__core_Optima_Core_Heap\n"
"initialize_optima__core_Optima_Core_Api\n"
"lean_initialize_runtime_module\n"
"lean_initialize_thread\n"
"lean_finalize_thread\n"
"lean_finalize_task_manager\n"
"lean_io_mark_end_initialization\n"
"lean_io_result_show_error\n"
"lean_free_object\n"
"lean_inc_ref_cold\n"
"lean_dec_ref_cold\n"
"lean_mark_mt\n"
"lean_mark_persistent\n")

        add_custom_command(
            OUTPUT "${LEAN_BUNDLE_DIR}/optima_lean_core.o"
            COMMAND "${CMAKE_COMMAND}"
                    "-DOBJS=$<TARGET_OBJECTS:optima_lean_objects>"
                    "-DLIBS=${LEAN_LINK_LIBS}"
                    "-DKEEP=${LEAN_KEEP_SYMBOLS}"
                    "-DLD=${CMAKE_LINKER}"
                    "-DOBJCOPY=${CMAKE_OBJCOPY}"
                    "-DOUT=${LEAN_BUNDLE_DIR}/optima_lean_core.o"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/lean_bundle.cmake"
            DEPENDS optima_lean_objects ${LEAN_LINK_LIBS} "${LEAN_KEEP_SYMBOLS}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/lean_bundle.cmake"
            COMMENT "Bundling Lean C IR + runtime into one symbol-localized object"
            VERBATIM
        )
        add_library(optima_lean_core STATIC "${LEAN_BUNDLE_DIR}/optima_lean_core.o")
        set_target_properties(optima_lean_core PROPERTIES LINKER_LANGUAGE C)
        target_link_libraries(optima PUBLIC optima_lean_core)
    endif()

    target_compile_definitions(optima PUBLIC OPTIMA_HAVE_LEAN=1 OPTIMA_PROOF_ID="${OPTIMA_PROOF_ID}")
    target_include_directories(optima SYSTEM PRIVATE "${LEAN_PREFIX}/include")
endif()

# ---------------------------------------------------------------- C interface
#
# liboptima_c (.so, .dylib, optima_c.dll): include/optima/optima_c.h for Python, .NET and other languages.
option(OPTIMA_BUILD_C_LIBRARY "Build the shared library with the C interface" ON)
if(OPTIMA_BUILD_C_LIBRARY)
    if(OPTIMA_USE_LEAN)
        # The prebuilt Lean runtime cannot go into a shared library on Linux. This one takes the sources and settings of
        # optima without it and uses the native queue, which keeps the same order (tests/test_queue.cpp).
        get_target_property(optima_c_definitions optima COMPILE_DEFINITIONS)
        list(FILTER optima_c_definitions EXCLUDE REGEX "^OPTIMA_HAVE_LEAN=|^OPTIMA_PROOF_ID=")
        get_target_property(optima_c_libraries optima LINK_LIBRARIES)
        list(REMOVE_ITEM optima_c_libraries optima_lean_core ${LEAN_LINK_LIBS})
        add_library(optima_c SHARED src/capi.cpp $<TARGET_PROPERTY:optima,SOURCES>)
        target_include_directories(optima_c PRIVATE $<TARGET_PROPERTY:optima,INCLUDE_DIRECTORIES>)
        target_compile_options(optima_c PRIVATE $<TARGET_PROPERTY:optima,COMPILE_OPTIONS>)
        target_link_options(optima_c PRIVATE $<TARGET_PROPERTY:optima,LINK_OPTIONS>)
        target_compile_definitions(optima_c PRIVATE ${optima_c_definitions})
        target_link_libraries(optima_c PRIVATE ${optima_c_libraries})
        target_compile_features(optima_c PRIVATE cxx_std_20)
    else()
        add_library(optima_c SHARED src/capi.cpp)
        target_link_libraries(optima_c PRIVATE optima)
    endif()
    target_compile_definitions(optima_c PRIVATE OPTIMA_C_BUILD)
    # Only the C functions are exported; on Windows those marked in the header.
    if(APPLE)
        target_link_options(optima_c PRIVATE -Wl,-dead_strip "LINKER:-exported_symbol,_optima_mesh_*" "LINKER:-exported_symbol,_optima_version" "LINKER:-exported_symbol,_optima_last_error" "LINKER:-exported_symbol,_optima_free")
    elseif(UNIX)
        target_link_options(optima_c PRIVATE -Wl,--gc-sections "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/cmake/optima_c.map")
    endif()
endif()

# ---------------------------------------------------------------- CLI

if(OPTIMA_BUILD_CLI)
    add_executable(optima_cli cli/main.cpp)
    set_target_properties(optima_cli PROPERTIES OUTPUT_NAME optima)
    target_link_libraries(optima_cli PRIVATE optima)
    if(APPLE)
        target_link_options(optima_cli PRIVATE -Wl,-dead_strip)
    elseif(UNIX)
        target_link_options(optima_cli PRIVATE -Wl,--gc-sections)
    endif()
endif()

# ---------------------------------------------------------------- Tests

if(OPTIMA_BUILD_TESTS)
    enable_testing()
    add_executable(optima_tests
        tests/test_main.cpp
        tests/test_queue.cpp
        tests/test_math.cpp
        tests/test_fpmath.cpp
        tests/test_image.cpp
        tests/test_io.cpp
        tests/test_mesh_spatial.cpp
        tests/test_pipeline.cpp
        tests/test_robust.cpp
        tests/test_capi.cpp
        src/capi.cpp
    )
    target_link_libraries(optima_tests PRIVATE optima)
    target_compile_definitions(optima_tests PRIVATE OPTIMA_C_BUILD)
    if(APPLE)
        target_link_options(optima_tests PRIVATE -Wl,-dead_strip)
    elseif(UNIX)
        target_link_options(optima_tests PRIVATE -Wl,--gc-sections)
    endif()
    foreach(suite queue math fpmath image io mesh spatial pipeline robust capi)
        add_test(NAME unit.${suite} COMMAND optima_tests ${suite}.)
    endforeach()
    # The impostor reference, where Python has numpy.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import numpy" RESULT_VARIABLE optima_numpy_missing OUTPUT_QUIET ERROR_QUIET)
        if(optima_numpy_missing EQUAL 0)
            add_test(NAME impostor_view COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/examples/impostor/test_view.py")
        endif()
    endif()
    # The bindings against the shared library, where Python or the .NET SDK is installed. Not with sanitizers: a library
    # built with them cannot be loaded into a program built without (the C interface is tested in optima_tests then).
    if(OPTIMA_BUILD_C_LIBRARY AND OPTIMA_SANITIZERS STREQUAL "OFF")
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_test(NAME python COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/bindings/python/test_optima.py")
            set_tests_properties(python PROPERTIES ENVIRONMENT "OPTIMA_C_LIBRARY=$<TARGET_FILE:optima_c>")
        endif()
        find_program(OPTIMA_DOTNET dotnet)
        if(OPTIMA_DOTNET)
            add_test(NAME dotnet COMMAND "${OPTIMA_DOTNET}" run --project "${CMAKE_CURRENT_SOURCE_DIR}/bindings/dotnet/test/OptimaTest.csproj"
                --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/dotnet" "-p:OptimaLibrary=$<TARGET_FILE:optima_c>")
            set_tests_properties(dotnet PROPERTIES ENVIRONMENT "DOTNET_CLI_TELEMETRY_OPTOUT=1;DOTNET_NOLOGO=1")
        endif()
    endif()
    if(OPTIMA_BUILD_CLI)
        # Contracted floating point gives different, equally valid bytes on every compiler.
        add_test(NAME cli COMMAND "${CMAKE_COMMAND}"
            "-DOPTIMA=$<TARGET_FILE:optima_cli>" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli_test"
            "-DCHECK_HASHES=$<NOT:$<BOOL:${OPTIMA_FP_CONTRACT}>>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_test.cmake")
    endif()
endif()

# ---------------------------------------------------------------- Benchmarks

if(OPTIMA_BUILD_BENCHMARKS)
    add_executable(optima_bench benches/bench_main.cpp)
    target_link_libraries(optima_bench PRIVATE optima)
    if(APPLE)
        target_link_options(optima_bench PRIVATE -Wl,-dead_strip)
    elseif(UNIX)
        target_link_options(optima_bench PRIVATE -Wl,--gc-sections)
    endif()
endif()

# ---------------------------------------------------------------- Install
#
# cmake --install <build> --prefix <dir> gives bin/optima, the manual page and, for native builds,
# the library, its headers and a CMake package: find_package(optima) -> optima::optima. A
# Lean-linked library refers to archives inside the Lean toolchain, so only its executable is
# installed.

include(GNUInstallDirs)
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/optima")
install(FILES man/optima.1 DESTINATION "${CMAKE_INSTALL_MANDIR}/man1")
if(OPTIMA_BUILD_CLI)
    install(TARGETS optima_cli RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()
if(OPTIMA_BUILD_C_LIBRARY)  # complete in itself, also with the Lean heap
    install(TARGETS optima_c LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
            ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    install(FILES include/optima/optima_c.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/optima")
    install(FILES bindings/python/optima.py bindings/dotnet/Optima.cs DESTINATION "${CMAKE_INSTALL_DATADIR}/optima/bindings")
endif()
if(NOT OPTIMA_USE_LEAN)
    include(CMakePackageConfigHelpers)
    set(OPTIMA_PACKAGE_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/optima")
    install(TARGETS optima EXPORT optimaTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    install(DIRECTORY include/optima DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
    install(EXPORT optimaTargets NAMESPACE optima:: DESTINATION "${OPTIMA_PACKAGE_DIR}")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/optimaConfig.cmake"
"include(CMakeFindDependencyMacro)
find_dependency(Threads)
include(\"\${CMAKE_CURRENT_LIST_DIR}/optimaTargets.cmake\")
")
    write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/optimaConfigVersion.cmake"
        COMPATIBILITY SameMinorVersion)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/optimaConfig.cmake"
                  "${CMAKE_CURRENT_BINARY_DIR}/optimaConfigVersion.cmake"
            DESTINATION "${OPTIMA_PACKAGE_DIR}")
endif()
