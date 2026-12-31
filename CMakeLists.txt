cmake_minimum_required(VERSION 3.16)

# On macOS, default the build architecture to the HOST's — not to whatever
# architecture `cmake` itself happens to be built for.
#
# CMake infers the target from the architecture of its OWN process, so an
# x86_64 cmake running under Rosetta on an Apple Silicon machine configures an
# x86_64 build from the documented command in README.md. That is not
# hypothetical: on the machine of record the only cmake is
# /usr/local/bin/cmake, an Intel-Homebrew x86_64 binary that precedes
# /opt/homebrew on PATH, so `cmake -S . -B build && cmake --build build`
# produced a TRANSLATED binary at the most-documented path in the project.
#
# It cost three separate gate defects before anyone looked at why: perf-guard
# and run-optbench both measured that binary instead of the native one, and
# doc-examples-diff swept the documentation with it. Translation costs a uniform
# 1.7-2x, so every one of those numbers was wrong in the same direction.
#
# hw.optional.arm64 answers for the HOST even when the asking process is
# translated; `uname -m` reports the caller's own architecture and would repeat
# the bug. An explicit -DCMAKE_OSX_ARCHITECTURES (build-x64, build-universal,
# and CI's release matrix) is left exactly as given.
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
  execute_process(COMMAND /usr/sbin/sysctl -n hw.optional.arm64
                  OUTPUT_VARIABLE _rakupp_host_arm64
                  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  # Only ACT on a positive answer. If sysctl is missing or silent we do not know
  # the host, and guessing "x86_64" there would force a translated build on the
  # very machines this block exists to protect — a worse failure than the one it
  # fixes, and a silent one. Say nothing and let CMake behave exactly as before.
  if(_rakupp_host_arm64 STREQUAL "1")
    set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Build for the host architecture" FORCE)
    message(STATUS "rakupp: building for the host architecture arm64")
  elseif(_rakupp_host_arm64 STREQUAL "0")
    set(CMAKE_OSX_ARCHITECTURES "x86_64" CACHE STRING "Build for the host architecture" FORCE)
    message(STATUS "rakupp: building for the host architecture x86_64")
  else()
    message(STATUS "rakupp: could not determine the host architecture; leaving "
                   "CMAKE_OSX_ARCHITECTURES to CMake. If this build comes out "
                   "translated, pass -DCMAKE_OSX_ARCHITECTURES explicitly.")
  endif()
endif()

project(RakuPP VERSION 5.13.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Profile-guided optimization, for release builds (tools/pgo-profile.sh makes the
# profile; docs/dev/findings/pgo-2026-12-21 has the numbers: the workloads take a
# fifth less time). Off by default: a profile fits the commit it was made from.
option(RAKUPP_PGO_GENERATE "Instrument rakupp to write a profile (Clang)" OFF)
set(RAKUPP_PGO_PROFILE "" CACHE FILEPATH "Optimize with this .profdata file (Clang)")
if(RAKUPP_PGO_GENERATE OR RAKUPP_PGO_PROFILE)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR MSVC)
    message(FATAL_ERROR "RAKUPP_PGO_* needs Clang: other compilers have other profile formats")
  endif()
  if(RAKUPP_PGO_GENERATE AND RAKUPP_PGO_PROFILE)
    message(FATAL_ERROR "RAKUPP_PGO_GENERATE makes a profile and RAKUPP_PGO_PROFILE uses one: pick one")
  endif()
  if(RAKUPP_PGO_GENERATE)
    # (the directory takes what a run without LLVM_PROFILE_FILE writes: a test may
    # start a rakupp in an empty environment)
    add_compile_options("-fprofile-generate=${CMAKE_BINARY_DIR}/profraw")
    add_link_options("-fprofile-generate=${CMAKE_BINARY_DIR}/profraw")
  else()
    if(NOT EXISTS "${RAKUPP_PGO_PROFILE}")
      message(FATAL_ERROR "RAKUPP_PGO_PROFILE: no file ${RAKUPP_PGO_PROFILE}")
    endif()
    # (a function that differs from the one profiled, as an #if for the other
    # architecture makes it, is built without a profile: no cause for a warning)
    add_compile_options("-fprofile-use=${RAKUPP_PGO_PROFILE}" -Wno-profile-instr-out-of-date
                        -Wno-profile-instr-unprofiled -Wno-backend-plugin)
    # A loop kernel is a tree of nodes, each called through its function pointer.
    # Clang tests for the functions the training called most before it makes such
    # a call, and in a loop of other nodes every test is wasted: with Clang 22 on
    # Linux tools/bench/objects-steady took half as long again. Apple's Clang does
    # not do it here (the option changes no instruction count on macOS).
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
      set_source_files_properties(src/IntKernel.cpp PROPERTIES COMPILE_OPTIONS "-mllvm;-disable-icp=true")
    endif()
  endif()
endif()

# Each floating-point operation rounds on its own: GCC joins a product and a sum
# into one where the machine can (arm64), and the answers' last digits move.
# (Clang does so only within an expression; ComplexOps.h and IntKernel.cpp say no.)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  add_compile_options(-ffp-contract=off)
endif()

if(MSVC)
  # Static CRT (/MT) by default: `--exe` compiles user programs with /MT and
  # links them against rakupp_rt.lib, so the library must match or every link
  # fails with LNK2038 RuntimeLibrary mismatch (issue #1). The CI release build
  # passes the same value explicitly; -DCMAKE_MSVC_RUNTIME_LIBRARY on the
  # command line still overrides this.
  if(NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
  # /utf-8 is essential — the sources contain UTF-8 string literals (Raku's ｢｣
  # match quotes, Unicode tables); without it MSVC decodes them as the system
  # codepage and corrupts them. /EHsc = standard C++ exceptions; /Zc:__cplusplus
  # reports the real value; /permissive- for conformance. The /wd disables silence
  # the pervasive intentional 64<->32 narrowing in the numeric tower.
  #
  # /bigobj raises the per-object section cap from 2^16-1 to 2^32. Release
  # implies /Gy, so every function is its own COMDAT section, and Interpreter.cpp
  # — 33,000 lines, the largest hand-written TU — grew past the limit and failed
  # with "C1128: number of sections exceeded object file format limit". Nothing
  # is lost by setting it: the flag only widens a header field, link.exe has
  # understood the format since VS2005, and it costs no run time and no binary
  # size. It is directory-scope so the next TU to grow does not repeat the
  # lesson. (The MinGW leg is left alone deliberately — gas has its own
  # -Wa,-mbig-obj, but that build is green and this is not the moment to change
  # its object format on a hunch.)
  add_compile_options(/W3 /EHsc /permissive- /Zc:__cplusplus /utf-8 /bigobj
                      /wd4244 /wd4267 /wd4146 /wd4018 /wd4996)
  add_compile_definitions(_USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS
                          NOMINMAX WIN32_LEAN_AND_MEAN)
else()
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

# Single source of truth for the version — bump `project(... VERSION ...)` above.
add_compile_definitions(RAKUPP_VERSION="${PROJECT_VERSION}")

# ---- build identity ---------------------------------------------------------
# `git describe --always --dirty=-modified` + the build date, regenerated per build
# (not at configure time — see cmake/BuildInfo.cmake for why) into a header that
# only src/BuildInfo.cpp includes. copy_if_different keeps an unchanged build
# from touching it, so this costs one recompiled file per commit and nothing at
# all otherwise. Exposed to Raku as $*RAKU.compiler.build / .build-date.
set(RAKUPP_BUILD_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/rakupp_build.h")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
include_directories("${CMAKE_CURRENT_BINARY_DIR}/generated")
# Stamp once at CONFIGURE time as well, so the header exists before anything is
# compiled. Without it the first compile of BuildInfo.cpp sees no header, its
# __has_include is false, and no dependency on the header is ever recorded — so
# the file it later generates would never trigger a recompile and the binary
# would report "unknown" forever.
execute_process(COMMAND "${CMAKE_COMMAND}"
                        -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                        -DOUT_FILE=${RAKUPP_BUILD_HEADER}
                        -DVERSION=${PROJECT_VERSION}
                        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/BuildInfo.cmake")
add_custom_target(rakupp_build_info ALL
  BYPRODUCTS "${RAKUPP_BUILD_HEADER}"
  # No inner quotes: VERBATIM passes the argument through as written, so
  # -DOUT_FILE="…" would make the quotes part of the path itself.
  COMMAND "${CMAKE_COMMAND}"
          -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
          -DOUT_FILE=${RAKUPP_BUILD_HEADER}
          -DVERSION=${PROJECT_VERSION}
          -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/BuildInfo.cmake"
  COMMENT "Stamping build identity (git describe + date)"
  VERBATIM)

find_package(Threads REQUIRED)

file(GLOB_RECURSE RAKUPP_SOURCES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

# The runtime (everything except the CLI entry point) is a static library, so
# it can be linked both into `rakupp` and into standalone executables produced
# by `rakupp --compile`.
set(RAKUPP_MAIN "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
list(REMOVE_ITEM RAKUPP_SOURCES "${RAKUPP_MAIN}")
# The REPL belongs to the CLI, not the runtime: keeping it out of rakupp_rt means
# no `--exe` binary carries a line editor it can never reach.
set(RAKUPP_REPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Repl.cpp")
list(REMOVE_ITEM RAKUPP_SOURCES "${RAKUPP_REPL}")
# The JavaScript backend (--target=js) and its embedded runtime are CLI-only for
# the same reason: no `--exe` binary transpiles, and the 200 KB runtime blob
# would otherwise ride along in every one of them.
set(RAKUPP_JS "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/Js.cpp"
              "${CMAKE_CURRENT_SOURCE_DIR}/src/JsRuntimeSrc.cpp")
list(REMOVE_ITEM RAKUPP_SOURCES ${RAKUPP_JS})
# The board backends (--target=arduino, --target=microbit) likewise: only the CLI transpiles.
set(RAKUPP_ARDUINO "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/Arduino.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/MicroBit.cpp")
list(REMOVE_ITEM RAKUPP_SOURCES ${RAKUPP_ARDUINO})
# The C++ backend is CLI-only on the same reasoning, and it is the one that
# costs the most: Codegen.cpp is the biggest object in the tree (663 KB), and no
# `--exe` binary transpiles either. (The tier-up a generated binary can switch
# on is copy-and-patch, which lowers from the AST and emits no C++ at all: see
# rakuppCnpBundled.)
# (…with the pieces of it that live in files of their own)
set(RAKUPP_CODEGEN "${CMAKE_CURRENT_SOURCE_DIR}/src/Codegen.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/Operators.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/MultiOrder.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/ClassRefusal.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/Introspection.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/Refusals.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/Autothread.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/NestedClass.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/ModifierDecls.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/RoutineScan.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/TypeConsts.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/Whatever.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/Reread.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/KernelBridge.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/CallSites.cpp"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/MagicScope.cpp")
list(REMOVE_ITEM RAKUPP_SOURCES ${RAKUPP_CODEGEN})
# `--doc-links` and the docs.raku.org index it resolves against (~300 KB of
# rows) belong to the CLI as well: no `--exe` binary links a program to its
# documentation. Raku.js compiles them in — the playground's Docs pane is
# the same code (rakujs/build.sh takes every src/*.cpp).
set(RAKUPP_DOCLINKS "${CMAKE_CURRENT_SOURCE_DIR}/src/DocLinks.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/src/raku_docs_index_gen.cpp")
list(REMOVE_ITEM RAKUPP_SOURCES ${RAKUPP_DOCLINKS})
# `rakupp install`, `rakupp doc` and `rakupp upgrade` are Raku programs
# compiled into the CLI: cmake/EmbedTools.cmake turns tools/install.raku,
# tools/doc.raku, tools/upgrade.raku and the two guides `doc` reads into byte
# arrays, HERE, at build time. Nothing generated is checked in — those five
# files stay the only copy of their own contents —
# and nothing is looked up beside the executable at run time, so a binary on
# its own has a working installer.
#
# It is CLI-only for the same reason as the JS backend above: the command words
# exist only in main.cpp, no `--exe` binary can reach either tool, and the
# 160 KB of text would otherwise ride along in every one of them.
#
# The custom command lists all four inputs, so editing a guide regenerates and
# rebuilds exactly this one translation unit; EmbedTools.cmake writes through
# copy_if_different, so touching one without changing it rebuilds nothing.
set(RAKUPP_TOOLS "${CMAKE_CURRENT_BINARY_DIR}/EmbeddedTools.cpp")
# Same shape as rakupp_build_info above, and for the same reason. EmbedTools.cmake
# writes the .cpp through copy_if_different, so an input that was touched but not
# changed leaves its timestamp alone and the 800 KB translation unit does not
# recompile. That only works if the .cpp is NOT the rule's output: a custom
# command whose output keeps an old timestamp is re-run on every build forever,
# and listing a stamp alongside it makes Make chain the two and recompile
# instead. So the stamp is the output, a target wraps it, and the .cpp is an
# ordinary GENERATED source that the target is merely ordered before.
set(RAKUPP_TOOLS_STAMP "${CMAKE_CURRENT_BINARY_DIR}/EmbeddedTools.stamp")
add_custom_command(
  OUTPUT "${RAKUPP_TOOLS_STAMP}"
  # Ninja plans the whole build before it starts: not told that this rule also
  # writes the .cpp, it linked the old one, and an edited installer reached the
  # binary one build late.
  BYPRODUCTS "${RAKUPP_TOOLS}"
  # No inner quotes: VERBATIM passes each argument through as written.
  COMMAND "${CMAKE_COMMAND}"
          -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
          -DOUT_FILE=${RAKUPP_TOOLS}
          -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedTools.cmake"
  COMMAND "${CMAKE_COMMAND}" -E touch "${RAKUPP_TOOLS_STAMP}"
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/install.raku"
          "${CMAKE_CURRENT_SOURCE_DIR}/tools/doc.raku"
          "${CMAKE_CURRENT_SOURCE_DIR}/tools/upgrade.raku"
          "${CMAKE_CURRENT_SOURCE_DIR}/docs/guide/REFERENCE.md"
          "${CMAKE_CURRENT_SOURCE_DIR}/docs/guide/FEATURES.md"
          "${CMAKE_CURRENT_SOURCE_DIR}/rakulib/NativeHelpers/Blob.rakumod"
          "${CMAKE_CURRENT_SOURCE_DIR}/rakulib/NativeHelpers/CStruct.rakumod"
          "${CMAKE_CURRENT_SOURCE_DIR}/rakulib/NativeHelpers/Pointer.rakumod"
          "${CMAKE_CURRENT_SOURCE_DIR}/rakulib/JSON/Native/Raku.rakumod"
          "${CMAKE_CURRENT_SOURCE_DIR}/rakulib/Arduino.rakumod"
          "${CMAKE_CURRENT_SOURCE_DIR}/rakulib/Arduino/LEDMatrix.rakumod"
          "${CMAKE_CURRENT_SOURCE_DIR}/rakulib/Arduino/WiFi.rakumod"
          "${CMAKE_CURRENT_SOURCE_DIR}/rakulib/Telemetry.rakumod"
          "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/ArduinoSim.h"
          "${CMAKE_CURRENT_SOURCE_DIR}/rakulib/MicroBit.rakumod"
          "${CMAKE_CURRENT_SOURCE_DIR}/src/codegen/MicroBitSim.h"
          "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedTools.cmake"
  COMMENT "Embedding the install, doc and upgrade tools"
  VERBATIM)
add_custom_target(rakupp_embed_tools DEPENDS "${RAKUPP_TOOLS_STAMP}")
set_source_files_properties("${RAKUPP_TOOLS}" PROPERTIES GENERATED TRUE)

# ---- the SLIM archive split (SLIM-PLAN P2) ----------------------------------
# The four cuttable feature groups live in their own archives, so `--exe` can
# later link a stub in place of any of them (P3). Nothing is cut yet: the CLI
# and every `--exe` binary still link all five, and total shipped bytes only
# grow by the archive headers. The grouping mirrors ucd_seam.h:
#   ucd_names  NAMES + NUMV            (uniname/uniparse/unival)
#   ucd_coll   the DUCET triple        (unicmp/coll/.collate)
#   ucd_props  SCRIPTS, BLOCKS, BIDI,  (uniprop by name, <:Script<…>>,
#              the props2 tables,       <:Line_Break<…>>, <:Math>; not the
#              the binary properties    bidi mirror map, which the Lexer
#                                       needs, nor the ID_Continue and
#                                       Unified_Ideograph copies in
#                                       unicode_props_core_gen.cpp)
#   parse      Lexer + Parser          (EVAL, require, runtime regexes)
set(RAKUPP_UCD_NAMES_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/unicode_names.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/unicode_seq_gen.cpp")
set(RAKUPP_UCD_COLL_SOURCES  "${CMAKE_CURRENT_SOURCE_DIR}/src/unicode_coll_gen.cpp")
set(RAKUPP_UCD_PROPS_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/unicode_props_gen.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/unicode_scripts_gen.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/unicode_blocks_gen.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/unicode_bidi_gen.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/unicode_props2_gen.cpp")
set(RAKUPP_PARSE_SOURCES     "${CMAKE_CURRENT_SOURCE_DIR}/src/Lexer.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/Parser.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/ParserRegexCheck.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/ParserPackages.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/ParserWordPairs.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/ParserInterp.cpp"
                             # `.AST` IS the parser, so the RakuAST:: registry
                             # rides the same archive and the same stub seam.
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/RakuAstClasses.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/RakuAstDeparse.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/RakuAstView.cpp"
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/RakuAstDump.cpp"
                             # --fmt parses (twice: the input, and its own
                             # output for the semantic gate), so it rides the
                             # parse archive and the same stub seam.
                             "${CMAKE_CURRENT_SOURCE_DIR}/src/Fmt.cpp")
# The stubs (P3) are the OTHER half of the seam — throwing doubles linked in
# place of a feature's real archive when --slim cuts it. They must never sit
# in the same link as the real thing (an ODR violation waiting for a
# link-order change), so they come out of the glob before anything snapshots
# it: not in rt, not in librakupp, only in their own archive.
file(GLOB RAKUPP_STUBS_SOURCES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/stubs/*.cpp")
list(REMOVE_ITEM RAKUPP_SOURCES ${RAKUPP_STUBS_SOURCES})
# The shared library keeps the FULL list: librakupp is the interpreter, the
# interpreter never slims, and in particular it always carries the parser —
# rk_eval/rk_run ARE the parser (SLIM-PLAN, "librakupp pins `eval`").
set(RAKUPP_ALL_SOURCES ${RAKUPP_SOURCES})
list(REMOVE_ITEM RAKUPP_SOURCES ${RAKUPP_UCD_NAMES_SOURCES} ${RAKUPP_UCD_COLL_SOURCES}
                                ${RAKUPP_UCD_PROPS_SOURCES} ${RAKUPP_PARSE_SOURCES})

# ---- the copy-and-patch stencil table (`--cnp`) ------------------------------
#
# docs/dev/plans/CNP-PLAN.md. `src/cnp/stencils.c` is compiled HERE, once, by
# the machine building rakupp, and `tools/cnp-extract` turns the object file
# into a C++ table of byte arrays and holes. That table is what ships: at run
# time the emitter copies and patches those bytes, so a user running a Raku
# program needs no C compiler at all.
#
# Nothing here can fail the build. A platform the extractor cannot read or a
# cross-compile produces an EMPTY table; `--cnp` then reports that it has no
# stencils and the program runs interpreted, exactly as it does today.
#
# A universal macOS build gets one table per architecture (P5a). It compiles
# every source once per architecture, so the stencils are compiled and
# extracted once for each, into a file of its own whose contents sit under
# that architecture's preprocessor test (cnp-extract --guard): each slice
# compiles both files and finds its own table in one of them.
set(RAKUPP_CNP_GEN "${CMAKE_CURRENT_BINARY_DIR}/generated/CnpStencils.cpp")
list(LENGTH CMAKE_OSX_ARCHITECTURES RAKUPP_CNP_NARCH)
set(RAKUPP_CNP_ON ON)
set(RAKUPP_CNP_ARCHS "native")
if(CMAKE_CROSSCOMPILING)
  set(RAKUPP_CNP_ON OFF)
  set(RAKUPP_CNP_WHY "a cross-compile cannot run the extractor")
elseif(RAKUPP_CNP_NARCH GREATER 1)
  set(RAKUPP_CNP_ARCHS ${CMAKE_OSX_ARCHITECTURES})
  foreach(RAKUPP_CNP_A IN LISTS RAKUPP_CNP_ARCHS)
    if(NOT RAKUPP_CNP_A MATCHES "^(arm64|x86_64)$")
      set(RAKUPP_CNP_ON OFF)
      set(RAKUPP_CNP_WHY "no stencil table for the ${RAKUPP_CNP_A} slice of a universal build")
    endif()
  endforeach()
endif()

# MSVC's driver takes none of the flags below and its object format is not one
# the extractor reads, so a Windows build takes the empty-table path rather than
# failing. MinGW compiles fine and produces COFF, which the extractor also does
# not read — it says so and writes an empty table, which is the same outcome by
# a longer road.
if(RAKUPP_CNP_ON AND NOT (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang|IntelLLVM"))
  set(RAKUPP_CNP_ON OFF)
  set(RAKUPP_CNP_WHY "the stencils need a GCC- or Clang-style driver")
endif()

# The flags are load-bearing, not taste:
#   -fno-*-unwind-tables   a code buffer has no unwind info and needs none,
#                          because no stencil may let an exception through
#   -fomit-frame-pointer   the fast stencils are leaves; a frame would be six
#                          stack operations per op for nothing
#   -fno-stack-protector   a guard would be one more global to relocate
#   -fPIC                  makes every reference to a hole go through the GOT
#                          form the patcher knows how to rewrite
#   -fno-jump-tables       a `switch` compiled to a table puts the table in
#                          .rodata on ELF x86-64, and a code buffer holds
#                          nothing but code (P5b)
if(RAKUPP_CNP_ON)
  set(RAKUPP_CNP_CFLAGS -O2 -std=c11 -fno-asynchronous-unwind-tables -fno-unwind-tables
                        -fomit-frame-pointer -fno-stack-protector -fno-jump-tables -fPIC)
  if(APPLE AND CMAKE_OSX_SYSROOT)
    list(APPEND RAKUPP_CNP_CFLAGS -isysroot ${CMAKE_OSX_SYSROOT})
  endif()
endif()
# What picks the instruction set, for one entry of RAKUPP_CNP_ARCHS: nothing
# for the host's own, `-arch` for a named one.
function(rakupp_cnp_arch_flags arch out)
  if(arch STREQUAL "native")
    if(APPLE AND CMAKE_OSX_ARCHITECTURES)
      set(${out} -arch ${CMAKE_OSX_ARCHITECTURES} PARENT_SCOPE)
    else()
      set(${out} "" PARENT_SCOPE)
    endif()
  else()
    set(${out} -arch ${arch} PARENT_SCOPE)
  endif()
endfunction()

# A GCC- or Clang-style driver is necessary but not sufficient: every stencil
# ends in a `musttail` call, and a compiler without that attribute rejects the
# file line by line. GCC grew `musttail` only in 15, so the compiler-ID test
# above let every older one straight through to a hard build failure -- which
# this section promises above it will never cause.
#
# So ask, rather than predict. Compiling the real file with the real flags is a
# quarter of a second at configure time and it answers for every reason a
# toolchain might refuse them, not just the one that was caught the hard way.
# Anything that says no takes the empty-table path, like any other platform
# that cannot carry stencils.
if(RAKUPP_CNP_ON)
  foreach(RAKUPP_CNP_A IN LISTS RAKUPP_CNP_ARCHS)
    rakupp_cnp_arch_flags(${RAKUPP_CNP_A} RAKUPP_CNP_AF)
    execute_process(
      COMMAND "${CMAKE_CXX_COMPILER}" -x c ${RAKUPP_CNP_CFLAGS} ${RAKUPP_CNP_AF} -c
              -o "${CMAKE_CURRENT_BINARY_DIR}/generated/cnp-probe.o"
              "${CMAKE_CURRENT_SOURCE_DIR}/src/cnp/stencils.c"
      RESULT_VARIABLE RAKUPP_CNP_PROBE_RC
      ERROR_VARIABLE  RAKUPP_CNP_PROBE_ERR
      OUTPUT_QUIET)
    file(REMOVE "${CMAKE_CURRENT_BINARY_DIR}/generated/cnp-probe.o")
    if(NOT RAKUPP_CNP_PROBE_RC EQUAL 0)
      set(RAKUPP_CNP_ON OFF)
      set(RAKUPP_CNP_WHY "this compiler will not compile the stencils")
      string(REGEX MATCH "[^\n]*error[^\n]*" RAKUPP_CNP_PROBE_FIRST "${RAKUPP_CNP_PROBE_ERR}")
      if(RAKUPP_CNP_PROBE_FIRST)
        message(STATUS "rakupp: the stencils did not compile: ${RAKUPP_CNP_PROBE_FIRST}")
      endif()
    endif()
  endforeach()
endif()

set(RAKUPP_CNP_GENS "")
if(RAKUPP_CNP_ON)
  add_executable(cnp_extract "${CMAKE_CURRENT_SOURCE_DIR}/tools/cnp-extract.cpp")
  target_include_directories(cnp_extract PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  foreach(RAKUPP_CNP_A IN LISTS RAKUPP_CNP_ARCHS)
    rakupp_cnp_arch_flags(${RAKUPP_CNP_A} RAKUPP_CNP_AF)
    if(RAKUPP_CNP_A STREQUAL "native")
      set(RAKUPP_CNP_OBJ "${CMAKE_CURRENT_BINARY_DIR}/generated/cnp_stencils.o")
      set(RAKUPP_CNP_OUT "${RAKUPP_CNP_GEN}")
      set(RAKUPP_CNP_GUARD "")
    else()
      set(RAKUPP_CNP_OBJ "${CMAKE_CURRENT_BINARY_DIR}/generated/cnp_stencils.${RAKUPP_CNP_A}.o")
      set(RAKUPP_CNP_OUT "${CMAKE_CURRENT_BINARY_DIR}/generated/CnpStencils.${RAKUPP_CNP_A}.cpp")
      set(RAKUPP_CNP_GUARD "--guard=${RAKUPP_CNP_A}")
    endif()
    # Compiled by the C++ driver with `-x c`, not by CMAKE_C_COMPILER: the project
    # declares only CXX, and making it need a second toolchain to build one object
    # file would be a new way for a configure to fail on a machine that was fine
    # before.
    add_custom_command(
      OUTPUT "${RAKUPP_CNP_OBJ}"
      COMMAND "${CMAKE_CXX_COMPILER}" -x c ${RAKUPP_CNP_CFLAGS} ${RAKUPP_CNP_AF} -c
              -o "${RAKUPP_CNP_OBJ}" "${CMAKE_CURRENT_SOURCE_DIR}/src/cnp/stencils.c"
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/cnp/stencils.c"
              "${CMAKE_CURRENT_SOURCE_DIR}/src/cnp/CnpAbi.h"
      COMMENT "Compiling the copy-and-patch stencils (${RAKUPP_CNP_A})"
      VERBATIM)
    add_custom_command(
      OUTPUT "${RAKUPP_CNP_OUT}"
      COMMAND cnp_extract "${RAKUPP_CNP_OBJ}" "${RAKUPP_CNP_OUT}" ${RAKUPP_CNP_GUARD}
      DEPENDS "${RAKUPP_CNP_OBJ}" cnp_extract
      COMMENT "Extracting the stencil table (${RAKUPP_CNP_A})"
      VERBATIM)
    list(APPEND RAKUPP_CNP_GENS "${RAKUPP_CNP_OUT}")
  endforeach()
else()
  message(STATUS "rakupp: --cnp has no stencils (${RAKUPP_CNP_WHY})")
  file(WRITE "${RAKUPP_CNP_GEN}"
"// GENERATED at configure time. ${RAKUPP_CNP_WHY}\n"
"#include \"cnp/CnpTable.h\"\n"
"namespace rakupp { namespace cnp {\n"
"// One placeholder element, never read: kCount is 0 and CnpEmit bails on that\n"
"// before it indexes anything. A zero-length array is a GCC/Clang extension\n"
"// that MSVC rejects outright, and this file has to compile everywhere.\n"
"const Stencil     kStencils[]     = { { nullptr, nullptr, 0, 0 } };\n"
"const char* const kStencilNames[] = { nullptr };\n"
"const char* const kHelperNames[]  = { nullptr };\n"
"const unsigned    kCount          = 0;\n"
"const unsigned    kHelperCount    = 0;\n"
"const char* const kArch           = \"none\";\n"
"} }\n")
endif()
if(NOT RAKUPP_CNP_ON)
  set(RAKUPP_CNP_GENS "${RAKUPP_CNP_GEN}")
endif()
set_source_files_properties(${RAKUPP_CNP_GENS} PROPERTIES GENERATED TRUE)
list(APPEND RAKUPP_SOURCES ${RAKUPP_CNP_GENS})
list(APPEND RAKUPP_ALL_SOURCES ${RAKUPP_CNP_GENS})
# The table is a source of rakupp_rt AND of rakupp_shared, and a custom command
# whose output two targets list is run by each of them: in a parallel build the
# two wrote the same object and the same table at once. One target owns the
# files and both libraries wait for it, so each finds them made.
if(RAKUPP_CNP_ON)
  add_custom_target(rakupp_cnp_table DEPENDS ${RAKUPP_CNP_GENS})
endif()

add_library(rakupp_rt STATIC ${RAKUPP_SOURCES})
# BuildInfo.cpp reads the stamped header, so the stamp has to run first.
add_dependencies(rakupp_rt rakupp_build_info)
if(TARGET rakupp_cnp_table)
  add_dependencies(rakupp_rt rakupp_cnp_table)
endif()
# Both spellings of the public headers resolve, because both exist after an
# install: an embedder gets <rakupp/rakupp.h> off include/, while `--exe`
# compiles generated code against the flat include/rakupp/ the install
# collapses everything into, where "rakupp_ext.h" is a plain sibling.
target_include_directories(rakupp_rt PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
                                            "${CMAKE_CURRENT_SOURCE_DIR}/include"
                                            "${CMAKE_CURRENT_SOURCE_DIR}/include/rakupp")
# ${CMAKE_DL_LIBS} is "dl" on Linux and empty everywhere else we build (Darwin,
# the BSDs and Windows all carry dlopen in libc). glibc 2.34 folded libdl into
# libc, so a modern Ubuntu links these without asking — but the release build
# runs in manylinux 2.28, whose glibc 2.28 still keeps libdl apart, and there
# dlopen/dlsym/dlclose/dlerror went unresolved at the executable link.
target_link_libraries(rakupp_rt PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
# the CJK encodings (gb2312, gb18030, windows-932) go through iconv where the
# platform has it without a port: in libc (glibc, musl, FreeBSD, NetBSD) or, on
# macOS, as a system library of its own. OpenBSD keeps iconv in a package under
# /usr/local and Windows has none, so there RAKUPP_HAVE_ICONV stays unset and the
# three encodings are simply absent. `--exe` links the same way (src/main.cpp).
# Windows is ruled out by name: an MSYS2 libiconv header #defines iconv_open,
# which check_symbol_exists accepts without linking anything.
set(RAKUPP_HAVE_ICONV OFF)
if(APPLE)
  set(RAKUPP_HAVE_ICONV ON)
  target_link_libraries(rakupp_rt PUBLIC iconv)
elseif(NOT WIN32)
  include(CheckSymbolExists)
  check_symbol_exists(iconv_open "iconv.h" RAKUPP_ICONV_IN_LIBC)
  if(RAKUPP_ICONV_IN_LIBC)
    set(RAKUPP_HAVE_ICONV ON)
  endif()
endif()
if(RAKUPP_HAVE_ICONV)   # its one caller; any new one joins this list
  set_property(SOURCE src/MethodCallPart3.cpp APPEND PROPERTY COMPILE_DEFINITIONS RAKUPP_HAVE_ICONV)
endif()
# On Windows, RK_API (rakupp_ext.h) expands to dllexport under RAKUPP_BUILDING,
# so the rk_* extension ABI lands in the export table of whatever links this
# library — the rakupp CLI and `--exe` binaries alike, either of which may host
# a dlopen'ed extension. Elsewhere the definition is a no-op.
target_compile_definitions(rakupp_rt PRIVATE RAKUPP_BUILDING)

if(WIN32)
  target_link_libraries(rakupp_rt PUBLIC ws2_32   # Winsock (sockets, WSAPoll)
                                         bcrypt)  # BCryptGenRandom (Data::Native)
  # Target Windows 8+ APIs (GetCurrentThreadStackLimits; WSAPoll needs Vista+).
  # MSVC's SDK headers default new enough, but MinGW's default _WIN32_WINNT can
  # be Windows 7 — which hides the declaration and breaks the build.
  target_compile_definitions(rakupp_rt PUBLIC _WIN32_WINNT=0x0602)
endif()

# The feature archives, plus the stub archive (P3). Each compiles with the
# same include path and flags as the runtime; none needs RAKUPP_BUILDING (no
# RK_API symbol lives in them).
foreach(feat rakupp_ucd_names rakupp_ucd_coll rakupp_ucd_props rakupp_parse rakupp_stubs)
  string(TOUPPER "${feat}_SOURCES" FEAT_VAR)
  add_library(${feat} STATIC ${${FEAT_VAR}})
  target_include_directories(${feat} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
                                             "${CMAKE_CURRENT_SOURCE_DIR}/include"
                                             "${CMAKE_CURRENT_SOURCE_DIR}/include/rakupp")
  if(WIN32)
    target_compile_definitions(${feat} PRIVATE _WIN32_WINNT=0x0602)
  endif()
endforeach()
# rt and parse reference each other (Runtime.cpp drives the Parser; the Parser
# builds AST nodes whose helpers live in rt — nfcNormalize among them).
# Declaring the cycle lets CMake repeat the archives on a single-pass linker
# (GNU ld) instead of leaving an unresolved symbol to the link order gods.
target_link_libraries(rakupp_rt INTERFACE rakupp_parse)
target_link_libraries(rakupp_parse INTERFACE rakupp_rt)
install(TARGETS rakupp_ucd_names rakupp_ucd_coll rakupp_ucd_props rakupp_parse
        rakupp_stubs ARCHIVE DESTINATION lib)

# ---- librakupp — the shared library a host loads (ABI-PLAN A0) --------------
# OFF by default: it recompiles every runtime source (PIC, hidden visibility),
# roughly doubling a clean build, and the plain CLI neither links nor loads it.
# Release and CI builds turn it on; a local edit-compile loop never needs it.
option(RAKUPP_BUILD_SHARED
  "Build librakupp, the shared library embedders and language bindings load" OFF)
# A TEST configuration, not a shipping one: link the CLI against librakupp so
# the full Roast/module surface exercises the runtime running out of the shared
# object. Implies default (not hidden) visibility, because the CLI needs the
# whole C++ surface — the shipped librakupp exports only the rk_* C ABI.
option(RAKUPP_LINK_SHARED
  "Link the rakupp CLI against librakupp instead of the static runtime (test config)" OFF)

if(RAKUPP_BUILD_SHARED OR RAKUPP_LINK_SHARED)
  # The FULL list, not the split one: librakupp is the interpreter, and the
  # interpreter never slims — in particular it always carries the parser
  # (SLIM-PLAN, "librakupp pins `eval`": rk_eval/rk_run ARE the parser).
  add_library(rakupp_shared SHARED ${RAKUPP_ALL_SOURCES})
  add_dependencies(rakupp_shared rakupp_build_info)   # same stamp as rakupp_rt
  if(TARGET rakupp_cnp_table)
    add_dependencies(rakupp_shared rakupp_cnp_table)
  endif()
  target_include_directories(rakupp_shared PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
                                                  "${CMAKE_CURRENT_SOURCE_DIR}/include"
                                                  "${CMAKE_CURRENT_SOURCE_DIR}/include/rakupp")
  target_link_libraries(rakupp_shared PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
  if(APPLE)
    target_link_libraries(rakupp_shared PUBLIC iconv)   # as rakupp_rt, above
  endif()
  target_compile_definitions(rakupp_shared PRIVATE RAKUPP_BUILDING)
  set_target_properties(rakupp_shared PROPERTIES
    OUTPUT_NAME rakupp
    POSITION_INDEPENDENT_CODE ON
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})
  if(RAKUPP_LINK_SHARED)
    # The test artifact must not wear the shipping name: with the CLI linking
    # it, it exports the whole C++ surface, and a librakupp.so that leaks
    # internals is exactly what tools/embed-smoke.raku exists to reject.
    set_target_properties(rakupp_shared PROPERTIES OUTPUT_NAME rakupp_testrt)
  else()
    # The shipping artifact: everything hidden except the RK_API-marked rk_*
    # surface. One leaked internal symbol is a permanent ABI liability —
    # tools/embed-smoke.raku checks the export table rather than assuming.
    set_target_properties(rakupp_shared PROPERTIES
      CXX_VISIBILITY_PRESET hidden
      VISIBILITY_INLINES_HIDDEN ON)
  endif()
  if(WIN32)
    if(NOT RAKUPP_LINK_SHARED)
      # librakupp.dll, not rakupp.dll: the executable's own import library (see
      # ENABLE_EXPORTS below) is already rakupp.lib, and the DLL's import
      # library must not fight it for the name. PREFIX "" stops MinGW doubling
      # the "lib" on the DLL; IMPORT_PREFIX is a SEPARATE property and stops it
      # doubling on the import library, which PREFIX alone did not -- the
      # MinGW leg was installing lib/liblibrakupp.dll.a, a name no -lrakupp
      # will ever find. (The test artifact keeps its rakupp_testrt name
      # everywhere.)
      set_target_properties(rakupp_shared PROPERTIES
        OUTPUT_NAME librakupp PREFIX "" IMPORT_PREFIX "")
    endif()
    target_link_libraries(rakupp_shared PUBLIC ws2_32 bcrypt)
    target_compile_definitions(rakupp_shared PUBLIC _WIN32_WINNT=0x0602)
  endif()
  # Only the shipping artifact installs; a test-configuration librakupp_testrt
  # must never land in a prefix.
  if(RAKUPP_BUILD_SHARED)
    install(TARGETS rakupp_shared
            LIBRARY DESTINATION lib ARCHIVE DESTINATION lib RUNTIME DESTINATION bin)
  endif()
endif()

add_executable(rakupp "${RAKUPP_MAIN}" "${RAKUPP_REPL}" ${RAKUPP_JS} ${RAKUPP_ARDUINO}
                      ${RAKUPP_CODEGEN} ${RAKUPP_DOCLINKS} ${RAKUPP_TOOLS})
# The blob is a GENERATED source, so the generator has to have run before this
# target compiles; nothing else links it.
add_dependencies(rakupp rakupp_embed_tools)
if(RAKUPP_LINK_SHARED)
  target_link_libraries(rakupp PRIVATE rakupp_shared)
else()
  target_link_libraries(rakupp PRIVATE rakupp_rt
                        rakupp_ucd_names rakupp_ucd_coll rakupp_ucd_props rakupp_parse)
endif()

# An extension resolves rk_* from the host executable at load time, the way a
# Python C extension resolves Py_*. Mach-O executables export their globals by
# default; ELF ones do not — without the dynamic-list an extension's first rk_*
# call dies with an "undefined symbol" error on Linux and the BSDs. The list
# exports exactly the rk_* glob, where -rdynamic would export every C++ symbol.
if(UNIX AND NOT APPLE)
  set(RAKUPP_DYNLIST "${CMAKE_CURRENT_SOURCE_DIR}/include/rakupp/rakupp_ext.dynlist")
  target_link_options(rakupp PRIVATE "-Wl,--dynamic-list=${RAKUPP_DYNLIST}")
  set_target_properties(rakupp PROPERTIES LINK_DEPENDS "${RAKUPP_DYNLIST}")
endif()
# Mach-O's default is the opposite problem: the executable exported every C++
# global too (2,878 symbols, 2,809 of them mangled), which marks it as having
# weak definitions, and dyld then resolves those on EVERY launch — 0.5 to 0.9 ms
# of the 3.3 ms an empty program took, paid again by each child a test starts.
# Hiding the mangled names leaves every C symbol exported (rk_*, extCall,
# main), so extensions and NativeCall see what they saw before, and the
# symbols stay in the symbol table for backtraces and `sample`.
if(APPLE)
  target_link_options(rakupp PRIVATE "-Wl,-unexported_symbol,__Z*")
endif()
# On Windows the RK_API dllexports (via rakupp_rt) put rk_* in rakupp.exe's
# export table; ENABLE_EXPORTS makes CMake treat the generated import library
# (rakupp.lib) as a real artifact, installed below, so an extension has
# something to link against — the piece EXTENSIONS.md promised but the build
# never produced.
if(WIN32)
  set_target_properties(rakupp PROPERTIES ENABLE_EXPORTS ON)
endif()

# ---- Windows: the export list is STATED, not inferred -----------------------
# ELF takes its list from include/rakupp/rakupp_ext.dynlist ({ rk_*; }), because
# a plain ELF executable keeps its symbols out of .dynsym. Windows was left to
# RK_API's __declspec(dllexport) alone, and that was not reaching the images:
# every release shipped librakupp.dll and rakupp.exe with ZERO rk_* exports, so
# MSVC emitted no import library, and nothing on Windows -- ctypes, bun:ffi, a
# C++ host, a dlopen'ed extension -- could use either. The bindings gate on the
# MSVC leg is what finally said so, with `function 'rk_new' not found`.
#
# The source is not at fault: the preprocessed EmbedApi.cpp carries dllexport on
# the declaration, MSVC honours exactly that shape in an isolated probe, and
# RAKUPP_BUILDING is in the generated project file. What eats it in the full
# compile is still unexplained -- so the list stops depending on inference and
# is handed to the linker, which is what the ELF side has always done. /EXPORT
# also forces the defining object into the link, which a static-library link
# (rakupp.exe -> rakupp_rt) otherwise has no reason to pull in at all.
#
# One source of truth: the names are read from the RK_API declarations in the
# two public headers -- the same set the dynlist glob covers -- so a new entry
# point needs no edit here.
set(RAKUPP_DEF "${CMAKE_CURRENT_BINARY_DIR}/rakupp_exports.def")
set(RAKUPP_EXPORT_NAMES "")
foreach(hdr rakupp.h rakupp_ext.h)
  file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/include/rakupp/${hdr}"
       _rk_lines REGEX "RK_API")
  foreach(_rk_line IN LISTS _rk_lines)
    if(_rk_line MATCHES "(rk_[A-Za-z0-9_]+)[ \t]*\\(")
      list(APPEND RAKUPP_EXPORT_NAMES "${CMAKE_MATCH_1}")
    endif()
  endforeach()
endforeach()
list(REMOVE_DUPLICATES RAKUPP_EXPORT_NAMES)
list(SORT RAKUPP_EXPORT_NAMES)
list(LENGTH RAKUPP_EXPORT_NAMES RAKUPP_EXPORT_COUNT)
# An empty .def exports nothing and looks exactly like success, which is the
# failure this whole thing exists to end. 48 today; the floor catches a header
# reformat that stops the regex matching, without pinning the exact number.
if(RAKUPP_EXPORT_COUNT LESS 40)
  message(FATAL_ERROR
    "rakupp: only ${RAKUPP_EXPORT_COUNT} rk_* entry points found in the public "
    "headers -- the export-list pattern no longer matches how they are declared")
endif()
string(REPLACE ";" "\n  " RAKUPP_EXPORT_BODY "${RAKUPP_EXPORT_NAMES}")
file(WRITE "${RAKUPP_DEF}"
     "; Generated from the RK_API declarations in include/rakupp/rakupp.h and\n"
     "; include/rakupp/rakupp_ext.h. Do not edit; see CMakeLists.txt.\n"
     "EXPORTS\n  ${RAKUPP_EXPORT_BODY}\n")
message(STATUS
  "rakupp: ${RAKUPP_EXPORT_COUNT} rk_* entry points in the Windows export list")
if(WIN32)
  target_sources(rakupp PRIVATE "${RAKUPP_DEF}")
  if(RAKUPP_BUILD_SHARED)
    target_sources(rakupp_shared PRIVATE "${RAKUPP_DEF}")
  endif()
endif()

# Install layout (so `--exe` works after `cmake --install`): the binary in bin/,
# the runtime static library in lib/, and every header in include/rakupp/ — the
# `--exe` compile step needs the headers to build the generated C++. findRuntime()
# in main.cpp looks for exactly this <prefix>/{bin,lib,include/rakupp} layout.
install(TARGETS rakupp RUNTIME DESTINATION bin ARCHIVE DESTINATION lib)
# raku++, the product's own name, as a second command: bin/raku++ -> rakupp.
# findRuntime() resolves the executable's REAL path, so the link is a whole
# engine and `raku++ --exe` compiles exactly as `rakupp --exe` does. Relative,
# so a moved prefix keeps it; made here so every archive, the .deb, Docker,
# Nix, Guix and a source install carry it with nothing else to remember.
# Not on Windows: a zip stores no links, so the installers make the
# raku++.exe symlink there instead, where Windows allows one. Never a copy.
# Unlike `raku`, which Rakudo owns, nothing else claims this name, so it is
# not a question.
if(NOT WIN32)
  install(CODE [[
    set(_rk_link "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/bin/raku++")
    message(STATUS "Installing: ${_rk_link} -> rakupp")
    file(CREATE_LINK rakupp "${_rk_link}" SYMBOLIC)
    list(APPEND CMAKE_INSTALL_MANIFEST_FILES "${_rk_link}")
  ]])
endif()
install(TARGETS rakupp_rt ARCHIVE DESTINATION lib)
# Two source directories, ONE destination. The split is public vs internal (see
# include/README.md), and it is a source-tree distinction only: `--exe` compiles
# generated C++ against a single flat -I, so the installed tree stays flat and
# an internal header may still say #include "rakupp_ext.h".
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/rakupp/"
        DESTINATION include/rakupp
        FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/src/"
        DESTINATION include/rakupp
        FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp")
# `rakupp install` and `rakupp doc` need nothing installed: both programs, and
# the two guides `doc` reads, are compiled into the binary (EmbedTools.cmake).
# libexec/rakupp/ is deliberately no longer written — a copy there would be
# read by nothing, and a stale one would be worse than nothing.
# The guides still install as documentation in their own right, and RAKUPP_DOCS
# still points `rakupp doc` at a working copy.
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/guide/REFERENCE.md"
              "${CMAKE_CURRENT_SOURCE_DIR}/docs/guide/FEATURES.md"
        DESTINATION share/rakupp/docs)
