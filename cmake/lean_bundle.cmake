# Bundles the compiled Lean C IR objects plus Lean's prebuilt runtime archives into
# one relocatable ELF object whose only global symbols are the C ABI used by the
# engine (src/verified.cpp). Everything else - including Lean's private libc++,
# libc++abi and mimalloc - becomes local, so it cannot collide with the caller's
# C++ standard library or allocator.
#
# Invoked by CMakeLists.txt (Linux only):
#   cmake -DOBJS=a.o;b.o -DLIBS=libA.a;libB.a -DKEEP=symbols.txt -DLD=/usr/bin/ld
#         -DOBJCOPY=/usr/bin/objcopy -DOUT=bundle.o -P lean_bundle.cmake

foreach(input IN LISTS OBJS LIBS)
    if(NOT EXISTS "${input}")
        message(FATAL_ERROR "lean_bundle: missing input '${input}'")
    endif()
endforeach()

get_filename_component(out_dir "${OUT}" DIRECTORY)
set(raw "${out_dir}/optima_lean_core_raw.o")
file(MAKE_DIRECTORY "${out_dir}")

execute_process(
    COMMAND "${LD}" -r -o "${raw}" ${OBJS} --start-group ${LIBS} --end-group
    COMMAND_ERROR_IS_FATAL ANY)

execute_process(
    COMMAND "${OBJCOPY}" "--keep-global-symbols=${KEEP}" "${raw}" "${OUT}"
    COMMAND_ERROR_IS_FATAL ANY)

file(REMOVE "${raw}")
