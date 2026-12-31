cmake_minimum_required(VERSION 3.20)
project(protoST VERSION 0.20.1 LANGUAGES CXX)

# The one place the version is written: every binary and library reads it
# through PROTOST_VERSION (include/protoST/STRuntime.h).
add_compile_definitions(PROTOST_VERSION="${PROJECT_VERSION}")

# Default to an optimised build. Without this a plain `cmake -B build` leaves
# CMAKE_BUILD_TYPE empty — GCC then compiles at -O0, and every casual build
# (and benchmark) runs unoptimised. RelWithDebInfo keeps debug symbols for
# profiling; override with -DCMAKE_BUILD_TYPE=Release for a stripped -O3 build.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS
        Debug Release RelWithDebInfo MinSizeRel)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(GNUInstallDirs)

# ThreadSanitizer build (the TSan CI job; docs/INSTALLATION.md, "Running the tests
# under ThreadSanitizer"). The flags are protoIO's PROTOIO_TSAN flags, applied
# to every target defined from here on: protoST's own, and the sibling
# ../protoIO when it is built as a subdirectory. TSan sees a race only in
# instrumented code and reports false positives around code it cannot see, so
# protoCore (a shared library, found as usual) must be a TSan build too, and
# protoIO is always the sibling ../protoIO, compiled here with these flags: an
# installed protoIO package is ignored, since nothing says how it was built.
# GCC and Clang only.
option(PROTOST_TSAN "Build with ThreadSanitizer (protoCore must be a TSan build too)" OFF)
if(PROTOST_TSAN)
    if(MSVC)
        message(FATAL_ERROR "PROTOST_TSAN needs GCC or Clang (-fsanitize=thread)")
    endif()
    add_compile_options(-fsanitize=thread -g -O1 -fno-omit-frame-pointer)
    add_link_options(-fsanitize=thread)
    # The TSan label (tests/CMakeLists.txt) sets TSAN_OPTIONS for each test.
    message(STATUS "protoST: ThreadSanitizer build (PROTOST_TSAN)")
endif()

# protoST's own targets link this for their warning flags: /W3 under MSVC, and
# with PROTOST_WARNINGS_AS_ERRORS (the Windows CI job) warnings are errors, so
# a new one fails the build instead of scrolling past. Other compilers keep
# their defaults.
option(PROTOST_WARNINGS_AS_ERRORS "Treat compiler warnings in protoST's own sources as errors (MSVC)" OFF)
add_library(protost_warnings INTERFACE)
if(MSVC)
    target_compile_options(protost_warnings INTERFACE /W3
        $<$<BOOL:${PROTOST_WARNINGS_AS_ERRORS}>:/WX>)
endif()

# Windows (MSVC) differences, gathered here so the targets below read the same
# on every platform. Outside Windows nothing in this block applies: the build
# keeps the compiler defaults, flags and libraries it always used.
if(MSVC)
    # Sources are UTF-8; the interpreter's big translation units need /bigobj.
    # The warning level is set per target (protost_warnings, below), so the
    # dependencies built in this tree (protoIO, Catch2) keep their own.
    add_compile_options(/utf-8 /bigobj)
    # M_PI and M_E from <cmath>; no min/max macros from <windows.h>.
    # getenv, fopen & co. are standard C here: no "unsafe" deprecation notes.
    add_compile_definitions(_USE_MATH_DEFINES NOMINMAX _CRT_SECURE_NO_WARNINGS)
    # 8 MiB stacks, the Linux default the engine's nesting limit is sized for
    # (kMaxNestedEngines, ExecutionEngine.cpp). The executable's reserve is
    # also what Windows gives every thread created without a size, including
    # protoCore's worker threads; the default would be 1 MiB.
    add_link_options(/STACK:8388608)
endif()
if(WIN32)
    # Windows has no rpath: a program finds its DLLs next to itself, so every
    # executable and DLL of the build goes to one directory.
    if(NOT CMAKE_RUNTIME_OUTPUT_DIRECTORY)
        set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    endif()
endif()

# --- protoCore -----------------------------------------------------------------
# Resolution order (Phase I, decision D-I1):
#   1. An installed protoCore CMake package: find_package(protoCore 2.0 CONFIG).
#      This is the only mode that checks protoCore's version and ABI, so it is
#      the only mode a distributable package may be built in. Name a prefix with
#      -DPROTO_CORE_PREFIX=<prefix> or -DCMAKE_PREFIX_PATH=<prefix>.
#   2. Developer fallback: the sibling source tree ../protoCore with one of its
#      build directories already populated. Search order build_release, build,
#      build_check - the first directory holding libprotoCore wins, and
#      build_release comes first so a leftover build/ cannot shadow it. Used
#      only when no installed package was found and no prefix was named;
#      refused by -DPROTOCORE_REQUIRE_PACKAGE=ON.
#
# The version floor is 2.11.0: instance-variable write groups publish a run
# of writes to `self` as one version with ProtoObject::setAttributes, which
# protoCore first provides in 2.11.0. Before that, 2.7.0 was the floor: the
# sources spell protoCore's 64-bit integers
# proto::proto_long / proto::proto_ulong (with PROTO_L, PROTO_UL and
# PROTO_FMT_U), which protoCore first provides in 2.7.0 -- long and unsigned
# long outside Windows, long long there. Before that, 2.6.1 was the floor: the
# worker pool grows while actors block in I/O (STRuntime::enterBlockingIO),
# which creates threads from worker threads, and before 2.6.1 protoCore's
# newThread detached the main program's roots when called there. (2.1.0
# brought ProtoMap, the hashed-collection helper and ProtoMPSCQueue; 2.6.0 the
# process-global mutable table.) The ceiling is the next major, because
# protoCore's major version and its soname move together.
# 3.0.0: methods receive their arguments as ProtoArguments /
# ProtoKeywordArguments descriptors (protoCore docs/CALLING_CONVENTION.md).
# 3.4.0: SOVERSION 5, ProtoContext::pendingRoot removed (ProtoContext's layout
# changed; protoST needs a rebuild, no source change).
# 3.5.0 keeps SOVERSION 5; protoST uses neither ProtoSet nor ProtoMultiset,
# whose equality 3.5.0 changed, so the floor stays 3.4.0. 3.5.2 (the
# release CI and the .deb build against) fixes a race in ProtoSpace::newThread
# that protoST reaches by starting workers from worker threads; it changes no
# API, so it is not the floor either.
# 3.6.1: the floor since protoST 0.13.0. Instances, closures and Arrays are
# clones of per-class templates made with ProtoObject::newClone, which
# protoCore first provides in 3.6.1 (object-shape model, SOVERSION still 5).
# A 3.6.0 library fails at start-up with an undefined ProtoObject::newClone.
set(PROTOCORE_MIN_VERSION      "3.6.1")
set(PROTOCORE_MIN_VERSION_FULL "3.6.1")
set(PROTOCORE_NEXT_MAJOR       "4.0.0")
set(PROTOCORE_ABI_SOVERSION    "5")
option(PROTOCORE_REQUIRE_PACKAGE
    "Require an installed protoCore CMake package; never fall back to ../protoCore" OFF)

if(DEFINED PROTO_CORE_PREFIX)
    list(APPEND CMAKE_PREFIX_PATH "${PROTO_CORE_PREFIX}")
endif()

find_package(protoCore ${PROTOCORE_MIN_VERSION} QUIET CONFIG)

if(protoCore_FOUND)
    if(NOT protoCore_SOVERSION STREQUAL PROTOCORE_ABI_SOVERSION)
        message(FATAL_ERROR
            "protoCore package at ${protoCore_DIR} declares SOVERSION "
            "${protoCore_SOVERSION}; protoST is built against SOVERSION "
            "${PROTOCORE_ABI_SOVERSION}. Install a matching protoCore.")
    endif()
    set(PROTOCORE_LIBRARY protoCore::protoCore)
    set(PROTOCORE_INCLUDE_DIRS "${protoCore_INCLUDE_DIR}")
    if(APPLE)
        # libprotoCore's install name is @rpath/libprotoCore.<N>.dylib: give
        # the build tree's executables the package's lib directory, or dyld
        # cannot start them (exit 127) when the prefix is not a default one.
        list(APPEND CMAKE_BUILD_RPATH "${protoCore_LIB_DIR}")
    endif()
    message(STATUS "protoST: installed protoCore ${protoCore_VERSION} "
                   "(SOVERSION ${protoCore_SOVERSION}) from ${protoCore_DIR}")
else()
    set(_protoCore_where "")
    if(DEFINED PROTO_CORE_PREFIX)
        set(_protoCore_where " under ${PROTO_CORE_PREFIX}")
    endif()
    if(DEFINED PROTO_CORE_PREFIX OR PROTOCORE_REQUIRE_PACKAGE)
        message(FATAL_ERROR
            "No protoCore >= ${PROTOCORE_MIN_VERSION_FULL} CMake package was "
            "found${_protoCore_where}.\n"
            "  A prefix holding only libprotoCore and protoCore.h is no longer "
            "accepted: without lib/cmake/protoCore/protoCoreConfig.cmake there "
            "is no way to tell protoCore 1.x from 2.x. Install protoCore "
            "${PROTOCORE_MIN_VERSION_FULL} or later:\n"
            "    cmake -S ../protoCore -B ../protoCore/build_release "
            "-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=<prefix>\n"
            "    cmake --build ../protoCore/build_release --target protoCore\n"
            "    cmake --install ../protoCore/build_release --component protoCore")
    endif()
    unset(_protoCore_where)
    message(WARNING
        "protoST: no installed protoCore package found; using the developer "
        "build in ../protoCore. This mode performs no package version check "
        "and must not be used to produce a distributable package (configure "
        "with -DPROTOCORE_REQUIRE_PACKAGE=ON to forbid it).")
    set(PROTOCORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../protoCore)
    # The result is cached in PROTOCORE_LIBRARY: pass -DPROTOCORE_LIBRARY=<path>
    # to choose explicitly, and delete the cache entry to search again.
    find_library(PROTOCORE_LIBRARY NAMES protoCore
        PATHS ${PROTOCORE_DIR}/build_release ${PROTOCORE_DIR}/build ${PROTOCORE_DIR}/build_check
        NO_DEFAULT_PATH)
    if(NOT PROTOCORE_LIBRARY)
        message(FATAL_ERROR
            "protoCore shared library not found. Build it first:\n"
            "  cd ${PROTOCORE_DIR} && cmake -B build_release -S . && cmake --build build_release --target protoCore")
    endif()
    get_filename_component(PROTOCORE_LIB_DIR "${PROTOCORE_LIBRARY}" DIRECTORY)
    if(APPLE)
        set(_protoCore_abi_file "${PROTOCORE_LIB_DIR}/libprotoCore.${PROTOCORE_ABI_SOVERSION}.dylib")
    else()
        set(_protoCore_abi_file "${PROTOCORE_LIB_DIR}/libprotoCore.so.${PROTOCORE_ABI_SOVERSION}")
    endif()
    if(NOT EXISTS "${_protoCore_abi_file}")
        message(FATAL_ERROR
            "The protoCore build in ${PROTOCORE_LIB_DIR} does not provide "
            "${_protoCore_abi_file}, so it is not SOVERSION "
            "${PROTOCORE_ABI_SOVERSION}. Rebuild ../protoCore from clean.")
    endif()
    unset(_protoCore_abi_file)
    # The developer tree has no version to check; probe for the newest API the
    # sources use instead (ProtoObject::newClone, protoCore's object-shape
    # model, first released in 3.6.1).
    file(STRINGS "${PROTOCORE_DIR}/headers/protoCore.h" _protoCore_newClone
         REGEX "newClone\\(")
    if(NOT _protoCore_newClone)
        message(FATAL_ERROR
            "The protoCore tree in ${PROTOCORE_DIR} predates "
            "ProtoObject::newClone (protoCore's object-shape model, 3.6.1); "
            "protoST's instance templates need it. Update and rebuild it.")
    endif()
    unset(_protoCore_newClone)
    set(PROTOCORE_INCLUDE_DIRS ${PROTOCORE_DIR} ${PROTOCORE_DIR}/headers)
    set(CMAKE_BUILD_RPATH "${PROTOCORE_LIB_DIR}")
    set(CMAKE_BUILD_RPATH_USE_LINK_PATH TRUE)
endif()

include_directories(${PROTOCORE_INCLUDE_DIRS} include)

# --- nlohmann/json: DAP message (de)serialization (F8) ---
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(FindOrFetchNlohmannJson)

add_library(protost_frontend STATIC
    src/frontend/Lexer.cpp
    src/frontend/Parser.cpp
    src/frontend/AST.cpp
    src/frontend/ASTPrinter.cpp
    src/frontend/Compiler.cpp
)
target_include_directories(protost_frontend PUBLIC
    src
    include
    ${PROTOCORE_INCLUDE_DIRS})

add_library(protost_runtime STATIC
    src/runtime/Venv.cpp
    src/runtime/BytecodeModule.cpp
    src/runtime/Disassembler.cpp
    src/runtime/STRuntime.cpp
    src/runtime/TimerService.cpp
    src/runtime/ExecutionEngine.cpp
    src/runtime/TransientPin.cpp
    src/runtime/Interrupt.cpp
    src/runtime/Bootstrap.cpp
    src/runtime/ConstantConstructor.cpp
    src/runtime/InstanceTemplate.cpp
    src/runtime/IvarModifiers.cpp
    src/runtime/ValueClass.cpp
    src/runtime/HandlerStack.cpp
    src/runtime/ScopedBindings.cpp
    src/runtime/ValueFormat.cpp
    src/debugger/DebuggerRuntime.cpp
    src/debugger/BreakpointTable.cpp
    src/primitives/int_prims.cpp
    src/primitives/math_prims.cpp
    src/primitives/fsum_prims.cpp
    src/primitives/fraction_prims.cpp
    src/primitives/time_prims.cpp
    src/primitives/bool_prims.cpp
    src/primitives/string_prims.cpp
    src/primitives/block_prims.cpp
    src/primitives/debugger_prims.cpp
    src/primitives/object_prims.cpp
    src/primitives/future_prims.cpp
    src/primitives/atom_prims.cpp
    src/primitives/scoped_value_prims.cpp
    src/primitives/state_prims.cpp
    src/primitives/exception_prims.cpp
    src/primitives/collection_prims.cpp
    src/primitives/value_collection_prims.cpp
    src/primitives/io_prims.cpp
    src/primitives/bytes_prims.cpp
    src/primitives/binfile_prims.cpp
    src/primitives/msgpack_prims.cpp
    src/primitives/timer_prims.cpp
    src/modules/STModuleProvider.cpp
    src/modules/STForeignSend.cpp
    src/repl/Repl.cpp
    src/dap/DapStdio.cpp
    src/dap/DapTransport.cpp
    src/dap/DapServer.cpp
)

# The dispatch loop is threaded (computed goto): each handler ends in its own
# indirect jump, so each is predicted from its own history. GCC first merges
# those jumps into one and then re-duplicates the shared block only when it is
# at most max-goto-duplication-insns long (8 by default); the dispatch block,
# which loads the jump table's address and decodes the next instruction, is
# longer, so without this the loop kept 2 to 3 indirect jumps instead of one
# per handler (0.10.0, review R3-4). The block must also stay below this limit:
# up to 0.19.2 it held the EXTEND loop, and 47 handlers shared one jump. GCC
# only: Clang keeps them apart, and MSVC has no computed goto.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(src/runtime/ExecutionEngine.cpp
        PROPERTIES COMPILE_OPTIONS "--param=max-goto-duplication-insns=32")
endif()
# Float fsum: and its two-sequence forms port CPython's math_fsum, whose
# error-free transformations need each + - * to be one rounded IEEE operation:
# a fused multiply-add would change the partials and the rounded products. GCC
# and Clang contract by default on targets with FMA (arm64; x86-64 with -march
# flags), so contraction is off for that one translation unit. MSVC (VS 2022)
# does not contract under its default /fp:precise.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(src/primitives/fsum_prims.cpp
        PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()
target_include_directories(protost_runtime PUBLIC src include ${PROTOCORE_INCLUDE_DIRS})
target_link_libraries(protost_runtime PUBLIC nlohmann_json::nlohmann_json)
target_link_libraries(protost_frontend PRIVATE protost_warnings)
target_link_libraries(protost_runtime PRIVATE protost_warnings)

# --- protoIO: files, processes, TCP, UDP, TLS and HTTP (io_prims.cpp) -------
# The POSIX I/O layer shared by the protoCore runtimes, linked statically, so
# the package gains no dependency on protoIO itself. Resolution order, the same
# as for protoCore: an installed CMake package (the protoio-dev deb, or any
# prefix given with -DCMAKE_PREFIX_PATH / a build tree given with
# -DprotoIO_DIR), else the sibling source tree ../protoIO built as part of
# this one. OpenSSL (TLS for sockets and https) comes with protoIO's PUBLIC
# link interface; dpkg-shlibdeps turns it into the package's libssl
# dependency.
#
# The floor is 0.8.0: the identity of an open file (file::stat(fd),
# file::pathOf, file::isSameFile and OpenOptions::nonBlocking, behind
# BinaryFile>>stat, realPath, isSameFileAs: and #nonBlocking). 0.7.1 made a
# socket's timeout bound a whole write, with a failed write reporting how many
# bytes it wrote (Error::bytesWritten, ConnectionTimedOut>>bytesWritten). 0.7.0 brought file::realPath
# (FileReference>>realPath). 0.6.0
# brought file::Stat::linkCount and file::linkCount(fd)
# (FileReference>>linkCount, BinaryFile>>linkCount). 0.5.0 brought
# random::bytes (ByteArray randomBytes:) and
# clock::utcMicroseconds (Time utcMicroseconds). 0.4.0 brought
# file::EndGuard, the end guard of BinaryFile (append:,
# writeAt:bytes:, truncateTo:), and Error::Kind::Conflict, its refusal
# (ProtoioErrors.h maps it to Error). 0.3.0 brought Error::Kind::Internal, a failure inside a library
# protoIO relies on (ProtoioErrors.h maps it to InternalError), with the binary
# encodings, digests and durable files the bytes work builds on. 0.2.3 brought
# readBufferedLine, which nextLine uses to take a line
# already in protoIO's read-ahead buffer without leaving the collector's
# quorum (io_prims.cpp). 0.2.2 made the listener on a host-less address
# dual-stack, so a client that tries ::1 first ("localhost" on Windows and
# macOS) is not refused there. 0.2.1 brought
# process::shell, which hands a command line to cmd.exe verbatim (OSProcess
# shell:). 0.2.0 brought, on Windows, the refusal of
# .bat/.cmd targets, a crashed child's exit code as 128 + signal, timeouts on
# console reads and open files that can be deleted or renamed. protoIO's
# package is compatible within one minor version (SameMinorVersion), so 0.1
# would refuse 0.2.x.
set(PROTOIO_MIN_VERSION "0.8.0")
if(NOT PROTOST_TSAN)
    find_package(protoIO ${PROTOIO_MIN_VERSION} CONFIG QUIET)
endif()
if(protoIO_FOUND)
    message(STATUS "protoST: installed protoIO ${protoIO_VERSION} from ${protoIO_DIR}")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../protoIO/CMakeLists.txt")
    message(STATUS "protoST: no installed protoIO package found; building the sibling ../protoIO")
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../protoIO"
                     "${CMAKE_CURRENT_BINARY_DIR}/_protoIO" EXCLUDE_FROM_ALL)
    # A source tree carries no version check of its own: compare here, with
    # the package's rule (SameMinorVersion): the same major.minor as the
    # floor, and a patch level at least the floor's. So 0.8.x is accepted from
    # 0.8.0 on, and 0.7.x and 0.9.x are refused, as an installed package is.
    get_directory_property(_protoIO_version
        DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../protoIO" DEFINITION PROJECT_VERSION)
    string(REGEX MATCH "^[0-9]+\\.[0-9]+" _protoIO_minor "${_protoIO_version}")
    string(REGEX MATCH "^[0-9]+\\.[0-9]+" _protoIO_floor_minor "${PROTOIO_MIN_VERSION}")
    if(NOT _protoIO_minor STREQUAL _protoIO_floor_minor
       OR _protoIO_version VERSION_LESS PROTOIO_MIN_VERSION)
        message(FATAL_ERROR
            "The sibling ../protoIO is version ${_protoIO_version}; protoST needs "
            "${PROTOIO_MIN_VERSION} or a later ${_protoIO_floor_minor}.x. Check out a "
            "matching protoIO.")
    endif()
    unset(_protoIO_version)
    unset(_protoIO_minor)
    unset(_protoIO_floor_minor)
else()
    message(FATAL_ERROR
        "protoIO not found: install the protoio-dev package, or check out "
        "https://github.com/gamarino/protoIO next to protoST (../protoIO).")
endif()
target_link_libraries(protost_runtime PRIVATE protoIO::protoio)
# The venv templates are compiled into the runtime (src/runtime/Venv.cpp), so
# `protost venv create` works the same from the build tree, an installation
# or an unpacked ZIP.
file(GLOB PROTOST_VENV_TEMPLATES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/venv_template/*")
set(PROTOST_VENV_TEMPLATES_H "${CMAKE_BINARY_DIR}/generated/VenvTemplates.h")
add_custom_command(
    OUTPUT "${PROTOST_VENV_TEMPLATES_H}"
    COMMAND ${CMAKE_COMMAND} -DTEMPLATE_DIR=${CMAKE_SOURCE_DIR}/src/venv_template
            -DOUTPUT=${PROTOST_VENV_TEMPLATES_H}
            -P ${CMAKE_SOURCE_DIR}/cmake/EmbedVenvTemplates.cmake
    DEPENDS ${PROTOST_VENV_TEMPLATES} ${CMAKE_SOURCE_DIR}/cmake/EmbedVenvTemplates.cmake
    COMMENT "Embedding the venv templates"
    VERBATIM)
target_sources(protost_runtime PRIVATE "${PROTOST_VENV_TEMPLATES_H}")
target_include_directories(protost_runtime PRIVATE "${CMAKE_BINARY_DIR}/generated")

# --- libreadline: line editing + history for the interactive REPL (F7) ---
if(WIN32)
    # Optional on Windows only: the console edits the line and keeps a history
    # itself, so without readline the REPL reads plain lines there
    # (src/repl/Repl.cpp, PROTOST_NO_READLINE).
    find_library(READLINE_LIBRARY NAMES readline)
    find_path(READLINE_INCLUDE_DIR NAMES readline/readline.h)
    if(NOT READLINE_LIBRARY OR NOT READLINE_INCLUDE_DIR)
        message(STATUS "protoST: no readline; the REPL uses the console's own line editing")
        set(READLINE_LIBRARY "")
        set(READLINE_INCLUDE_DIR "")
        target_compile_definitions(protost_runtime PRIVATE PROTOST_NO_READLINE)
    endif()
else()
    find_library(READLINE_LIBRARY NAMES readline REQUIRED)
    find_path(READLINE_INCLUDE_DIR NAMES readline/readline.h)
endif()
if(READLINE_INCLUDE_DIR)
    target_include_directories(protost_runtime PRIVATE ${READLINE_INCLUDE_DIR})
endif()
target_link_libraries(protost_runtime PUBLIC ${READLINE_LIBRARY})

# Windows finds a DLL next to the program that loads it. Copy the DLLs protoST
# needs -- protoCore, and OpenSSL through protoIO -- into the build's bin/, so
# protost and the tests run in place, and install them next to protost.exe
# (below), so an installation or the ZIP runs on its own. A target the
# runtime library depends on, not a post-build step of protost: the unit tests
# are run to list their cases as soon as they are linked.
if(WIN32)
    set(PROTOST_RUNTIME_DLLS "")
    if(TARGET ${PROTOCORE_LIBRARY})
        # The imported target's own DLL, whatever protoCore names it.
        list(APPEND PROTOST_RUNTIME_DLLS "$<TARGET_FILE:${PROTOCORE_LIBRARY}>")
    endif()
    # OpenSSL 3, the version protoIO was configured with: its DLLs carry the
    # major version and the architecture in their names
    # (libcrypto-3-x64.dll), so they are named exactly, never globbed, and a
    # missing one fails the configuration instead of shipping a package that
    # cannot start or loads a different OpenSSL. OpenSSL 3 is Apache-2.0
    # licensed; its licence ships with the DLLs.
    find_package(OpenSSL 3 REQUIRED)
    string(REGEX MATCH "^[0-9]+" PROTOST_OPENSSL_MAJOR "${OPENSSL_VERSION}")
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|arm64|aarch64")
        set(PROTOST_OPENSSL_ARCH "-arm64")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(PROTOST_OPENSSL_ARCH "-x64")
    else()
        set(PROTOST_OPENSSL_ARCH "")
    endif()
    get_filename_component(PROTOST_OPENSSL_BIN "${OPENSSL_INCLUDE_DIR}/../bin" ABSOLUTE)
    set(PROTOST_OPENSSL_DLLS "")
    foreach(_lib crypto ssl)
        set(_dll "lib${_lib}-${PROTOST_OPENSSL_MAJOR}${PROTOST_OPENSSL_ARCH}.dll")
        unset(PROTOST_OPENSSL_${_lib}_DLL CACHE)
        find_file(PROTOST_OPENSSL_${_lib}_DLL "${_dll}"
            HINTS "${PROTOST_OPENSSL_BIN}" "${OPENSSL_INCLUDE_DIR}/.."
            NO_DEFAULT_PATH)
        if(NOT PROTOST_OPENSSL_${_lib}_DLL)
            message(FATAL_ERROR
                "OpenSSL ${OPENSSL_VERSION} was found (headers in ${OPENSSL_INCLUDE_DIR}), "
                "but not its ${_dll} in ${PROTOST_OPENSSL_BIN}. Point OPENSSL_ROOT_DIR "
                "at an OpenSSL 3 installation that has its DLLs in bin/.")
        endif()
        list(APPEND PROTOST_OPENSSL_DLLS "${PROTOST_OPENSSL_${_lib}_DLL}")
    endforeach()
    unset(_dll)
    message(STATUS "protoST: OpenSSL ${OPENSSL_VERSION} DLLs: ${PROTOST_OPENSSL_DLLS}")
    list(APPEND PROTOST_RUNTIME_DLLS ${PROTOST_OPENSSL_DLLS})
    add_custom_target(protost_runtime_dlls
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PROTOST_RUNTIME_DLLS}
                "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        VERBATIM)
    add_dependencies(protost_runtime protost_runtime_dlls)
endif()

add_executable(protost src/main.cpp)
if(WIN32)
    # UTF-8 process code page: argv, getenv and paths are UTF-8 as elsewhere.
    target_sources(protost PRIVATE src/windows/utf8.manifest)
endif()
target_link_libraries(protost PRIVATE protost_frontend protost_runtime ${PROTOCORE_LIBRARY} ${READLINE_LIBRARY}
    protost_warnings)

enable_testing()
# Python 3 drives the DAP and terminal tests (and the documentation checks).
find_package(Python3 COMPONENTS Interpreter)

# The script tests are bash scripts. Windows cannot run a script directly, so
# there they run through the bash of Git for Windows (never System32\bash.exe,
# which is WSL); elsewhere the prefix is empty and the script is the command,
# as before.
if(WIN32)
    find_program(PROTOST_BASH bash HINTS "C:/Program Files/Git/bin" NO_DEFAULT_PATH)
    if(NOT PROTOST_BASH)
        message(WARNING "protoST: Git for Windows' bash not found; the script tests cannot run")
        set(PROTOST_BASH bash)
    endif()
    set(PROTOST_SH "${PROTOST_BASH}")
    # Git's POSIX tools (tr, wc, printf, ...), which the documentation's
    # OSProcess examples run; the bash scripts have them on PATH already.
    get_filename_component(PROTOST_POSIX_TOOLS "${PROTOST_BASH}/../../usr/bin" ABSOLUTE)
else()
    set(PROTOST_SH "")
endif()

# --- the `tsan` label ----------------------------------------------------------
# The tests that exercise more than one thread: every unit case, the actor,
# Future, Atom, timer and BinaryFile conformance programs (tests/CMakeLists.txt)
# and the concurrency CLI tests below. `ctest -L tsan` selects them in any
# build; in a PROTOST_TSAN build each also gets TSAN_OPTIONS (reports to
# files, tsan.supp) and the fixture that fails the run if any report was
# written (tests/tsan/reports.cmake).
set(PROTOST_TSAN_TEST_PROPERTIES LABELS tsan)
if(PROTOST_TSAN)
    if(CMAKE_VERSION VERSION_LESS 3.22)
        message(FATAL_ERROR "PROTOST_TSAN needs CMake 3.22 (ENVIRONMENT_MODIFICATION)")
    endif()
    set(PROTOST_TSAN_REPORT_DIR "${CMAKE_BINARY_DIR}/tsan-reports")
    # halt_on_error=0: a test runs to its end, so one run shows every race.
    # second_deadlock_stack=1: both stacks of a lock-order inversion.
    set(PROTOST_TSAN_OPTIONS
        "log_path=${PROTOST_TSAN_REPORT_DIR}/report halt_on_error=0 second_deadlock_stack=1 suppressions=${CMAKE_SOURCE_DIR}/tsan.supp")
    list(APPEND PROTOST_TSAN_TEST_PROPERTIES
        FIXTURES_REQUIRED tsan_reports
        ENVIRONMENT_MODIFICATION "TSAN_OPTIONS=set:${PROTOST_TSAN_OPTIONS}")
    # A conformance program also gets 900 s instead of run_conformance.sh's
    # 60 (CONFORMANCE_TIMEOUT): the BinaryFile stress programs take about a
    # minute under TSan. Applied by tests/CMakeLists.txt in a call of its own,
    # since a list value cannot travel inside PROTOST_TSAN_TEST_PROPERTIES.
    set(PROTOST_TSAN_CONFORMANCE_ENV
        "TSAN_OPTIONS=set:${PROTOST_TSAN_OPTIONS};CONFORMANCE_TIMEOUT=set:900")
    add_test(NAME tsan_reports_clear
        COMMAND ${CMAKE_COMMAND} -DDIR=${PROTOST_TSAN_REPORT_DIR} -DMODE=clear
                -P ${CMAKE_SOURCE_DIR}/tests/tsan/reports.cmake)
    add_test(NAME tsan_reports_check
        COMMAND ${CMAKE_COMMAND} -DDIR=${PROTOST_TSAN_REPORT_DIR} -DMODE=check
                -P ${CMAKE_SOURCE_DIR}/tests/tsan/reports.cmake)
    set_tests_properties(tsan_reports_clear PROPERTIES FIXTURES_SETUP tsan_reports LABELS tsan)
    set_tests_properties(tsan_reports_check PROPERTIES FIXTURES_CLEANUP tsan_reports LABELS tsan)
endif()

include(FindOrFetchCatch2)
add_subdirectory(tests)

add_test(NAME cli_help
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_help.sh $<TARGET_FILE:protost>)

add_test(NAME cli_dump_ast
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_dump_ast.sh
            $<TARGET_FILE:protost>
            ${CMAKE_SOURCE_DIR}/tests/fixtures)

add_test(NAME cli_venv
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_venv.sh $<TARGET_FILE:protost>)

add_test(NAME cli_eval
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_eval.sh $<TARGET_FILE:protost>)

add_test(NAME cli_io
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_io.sh $<TARGET_FILE:protost>)

# The Python interpreter the binary interop tests run, the one CMake found
# (never whatever `python3` is first on PATH, which on Windows can be the
# Microsoft Store stub). `none` when none was found (an empty argument
# would be dropped by older CMake): the tests then exit 77 with a SKIP line,
# a visible skip.
if(Python3_Interpreter_FOUND)
    set(PROTOST_TEST_PYTHON "${Python3_EXECUTABLE}")
else()
    set(PROTOST_TEST_PYTHON "none")
endif()

# BinaryFile's lock across processes: a second protoST process, and ProtoBase's
# owner lock through protoIO's peer script. The ProtoBase case exits 77 with a
# SKIP line when Python or the peer script is missing.
add_test(NAME cli_binary_lock
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_binary_lock.sh $<TARGET_FILE:protost> protost)
add_test(NAME cli_binary_lock_protobase
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_binary_lock.sh $<TARGET_FILE:protost> protobase
            "${PROTOST_TEST_PYTHON}" ${CMAKE_SOURCE_DIR}/../protoIO/tests/ownerlock_peer.py)
set_tests_properties(cli_binary_lock PROPERTIES TIMEOUT 60)
set_tests_properties(cli_binary_lock_protobase PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)

# CPython round trip: msgpack, packed numbers, digests and CRC-framed records,
# written by one side and verified byte for byte by the other. Exits 77 (a
# visible skip) when Python or its msgpack module is missing; CI installs
# msgpack, so there it runs.
add_test(NAME cli_binary_interop
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_binary_interop.sh $<TARGET_FILE:protost>
            "${PROTOST_TEST_PYTHON}" ${CMAKE_SOURCE_DIR}/tests/cli/interop_peer.py)
set_tests_properties(cli_binary_interop PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)

add_test(NAME cli_script_output
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_script_output.sh $<TARGET_FILE:protost>)

add_test(NAME cli_memory_bounded
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_memory_bounded.sh $<TARGET_FILE:protost>)

add_test(NAME cli_oom_clean
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_oom_clean.sh $<TARGET_FILE:protost>)

add_test(NAME cli_array_new_headroom
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_array_new_headroom.sh $<TARGET_FILE:protost>)

# cli_setinstvar_deprecation (W1) is retired: setInstVar:from:to: is removed in
# 0.20.0 (explicit-state spec §13.1, addendum A14). Its script is kept,
# unregistered; conformance setinstvar-removed.st pins the removal.

if(WIN32)
    # Ctrl-C is a console control event on Windows, which Git Bash cannot send
    # to a native program: the Windows variant runs in a console of its own.
    if(Python3_Interpreter_FOUND)
        add_test(NAME cli_sigint
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_sigint_windows.py
                    $<TARGET_FILE:protost>)
    endif()
else()
    add_test(NAME cli_sigint
        COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_sigint.sh $<TARGET_FILE:protost>)
endif()

add_test(NAME cli_inputs
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_inputs.sh $<TARGET_FILE:protost>)

# protoST uses protoCore's public API only: no internal header, no
# hand-copied pointer tags or cell layouts (see the script).
add_test(NAME src_public_api_only
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_src_public_api_only.sh
            ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/include)

add_test(NAME cli_shebang
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_shebang.sh $<TARGET_FILE:protost>)

add_test(NAME cli_actor_unobserved_error
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_actor_unobserved_error.sh $<TARGET_FILE:protost>)

add_test(NAME cli_diagnostics_nul
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_diagnostics_nul.sh $<TARGET_FILE:protost>)

add_test(NAME cli_print_nl
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_print_nl.sh $<TARGET_FILE:protost>)

add_test(NAME cli_transcript
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_transcript.sh $<TARGET_FILE:protost>)

add_test(NAME cli_error_location
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_error_location.sh $<TARGET_FILE:protost>)

# The benchmark harness fails on a missing or wrong VERIFIED result. The
# harness and its self-test (fake protost binaries are /bin/sh scripts) are
# POSIX tooling, so the self-test is not registered on Windows.
if(NOT WIN32)
add_test(NAME bench_harness_selftest
    COMMAND python3 ${CMAKE_SOURCE_DIR}/benchmarks/tests/test_harness.py)
endif()

add_test(NAME cli_unhandled_exception_label
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_unhandled_exception_label.sh $<TARGET_FILE:protost>)

add_test(NAME cli_repl_class_across_inputs
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_repl_class_across_inputs.sh $<TARGET_FILE:protost>)

add_test(NAME cli_repl_redeclare_stale_method
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_repl_redeclare_stale_method.sh $<TARGET_FILE:protost>)
add_test(NAME cli_repl_generated_new_in_place
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_repl_generated_new_in_place.sh $<TARGET_FILE:protost>)
add_test(NAME cli_repl_value_withall_pairs_gc
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_repl_value_withall_pairs_gc.sh $<TARGET_FILE:protost>)
add_test(NAME cli_repl_value_refusal
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_repl_value_refusal.sh $<TARGET_FILE:protost>)

add_test(NAME cli_unset_constant_error_reserved
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_unset_constant_error_reserved.sh $<TARGET_FILE:protost>)

add_test(NAME cli_callback_error_reported
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_callback_error_reported.sh $<TARGET_FILE:protost>)

add_test(NAME cli_buried_actor_deadlock
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_buried_actor_deadlock.sh $<TARGET_FILE:protost>)

add_test(NAME cli_helped_message_handler_actions
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_helped_message_handler_actions.sh $<TARGET_FILE:protost>)

# ScopedValue (LANGUAGE.md §8.8): bindings are hidden from another actor's
# message helped on the same worker (one worker), and stay reachable under GC
# pressure.
add_test(NAME cli_scoped_value_one_worker
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_scoped_value_one_worker.sh $<TARGET_FILE:protost>)
add_test(NAME cli_scoped_value_gc
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_scoped_value_gc.sh $<TARGET_FILE:protost>)
add_test(NAME cli_scoped_value_wait_in_binding
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_scoped_value_wait_in_binding.sh $<TARGET_FILE:protost>)

add_test(NAME cli_nested_wait_progress
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_nested_wait_progress.sh $<TARGET_FILE:protost>)

# S43: a wait past the helping cap parks until an event; it does not poll.
add_test(NAME cli_capped_wait_parks
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_capped_wait_parks.sh $<TARGET_FILE:protost>)

# S45: a program ends while a capped wait is pending, the pool running or
# paused. S46: a deadlock verdict whose last event is the program thread's park.
add_test(NAME cli_exit_capped_pending
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_exit_capped_pending.sh $<TARGET_FILE:protost>)
add_test(NAME cli_late_main_park
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_late_main_park.sh $<TARGET_FILE:protost>)

# S48: a wait that helps runs one message at a time, so a self-sending actor
# cannot bury it; timers settle, mailbox order and the single runner hold.
add_test(NAME cli_helping_bounded_turn
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_helping_bounded_turn.sh $<TARGET_FILE:protost>)

add_test(NAME cli_future_callback_barrier
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_future_callback_barrier.sh $<TARGET_FILE:protost>)

add_test(NAME cli_kernel
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_kernel.sh $<TARGET_FILE:protost> ${CMAKE_BINARY_DIR}/cli-scratch/kernel)
# cli_kernel measures startup in wall-clock time (a 100 ms budget), so it runs
# alone. Under `ctest -j2` it used to share the runner with
# cli_nested_wait_progress, whose 256 workers keep every core busy (about 80
# CPU-seconds in 15 s, measured locally): in the 0.10.0 assertions job the two
# overlapped and even `protost --version` took 146 ms, so the budget failed on
# the neighbour's load, not on protoST's startup (271 ms there, about 40 ms
# alone). Since 0.14.1 (S43) those workers park instead of polling, but a
# wall-clock budget still runs alone: any heavy neighbour can disturb it.
set_tests_properties(cli_kernel PROPERTIES RUN_SERIAL TRUE)

add_test(NAME cli_debugger
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_debugger.sh $<TARGET_FILE:protost> ${CMAKE_SOURCE_DIR}/tests/fixtures)

add_test(NAME cli_repl
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_repl.sh $<TARGET_FILE:protost>)

add_test(NAME cli_dap
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_dap.sh $<TARGET_FILE:protost>)

add_test(NAME cli_dap_session
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_dap_session.sh $<TARGET_FILE:protost>)

# The debuggee's prints reach the client as `output` events, not as raw bytes
# on the protocol channel; its stdin reads end of file.
add_test(NAME cli_dap_output
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_dap_output.sh $<TARGET_FILE:protost>)

# Exception breakpoints: the raised and uncaught filters, and the internal
# control flow (non-local returns, ensure:, loops) that must never stop.
add_test(NAME cli_dap_exceptions
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_dap_exceptions.sh $<TARGET_FILE:protost>)

# Stepping by line and call depth: next / stepIn / stepOut across methods and
# the engines blocks run in.
add_test(NAME cli_dap_stepping
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_dap_stepping.sh $<TARGET_FILE:protost>)

# One-thread stop: two actor threads at one breakpoint, stepping one while the
# other stays stopped, pause of a busy thread, collections while stopped.
add_test(NAME cli_dap_threads
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_dap_threads.sh $<TARGET_FILE:protost>)

# Conditions on the exception filters; conditional, hit-count and log
# breakpoints.
add_test(NAME cli_dap_conditions
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_dap_conditions.sh $<TARGET_FILE:protost>)

# Sources: pathMappings, sourceReference for files under no mapping (the
# kernel), the `source` request, loadedSources, breakpoints in later imports.
add_test(NAME cli_dap_sources
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_dap_sources.sh $<TARGET_FILE:protost>)

# D23 regression: un-drained actor mailbox load must not deadlock the
# scheduler. Non-deterministic when broken, so the test repeats the workload.
add_test(NAME cli_actor_stress
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_actor_stress.sh $<TARGET_FILE:protost>)

# D25 regression: several workers running a method for the first time at the
# same moment must not corrupt the heap. Non-deterministic when broken, so the
# test repeats the workload.
add_test(NAME cli_concurrent_first_call
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_concurrent_first_call.sh $<TARGET_FILE:protost>)

# S4 regression: blocking waits and the shutdown join while actors allocate
# must not hang or corrupt memory. Repeated.
add_test(NAME cli_gc_shutdown_stress
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_gc_shutdown_stress.sh $<TARGET_FILE:protost>)

# S15 regression: a workload that allocates far more than the heap ceiling
# allows must finish, which it can only do if collections reclaim. The fixture
# also runs it with the interpreter's safepoint hook disabled and requires that
# run to abort, so it cannot pass by accident.
add_test(NAME cli_gc_reclaims
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_gc_reclaims.sh $<TARGET_FILE:protost>)
add_test(NAME cli_gc_recursion_reclaims
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_gc_recursion_reclaims.sh $<TARGET_FILE:protost>)
# S3: an allocation-free loop must not stall a collection; the fixture is the
# deadlock shape (a thread spinning on a flag a collecting thread sets). Its
# control, with the safepoint hook disabled, is a unit case
# (tests/CMakeLists.txt, "S3: ... (hook disabled)").
add_test(NAME cli_gc_spin_safepoint
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_gc_spin_safepoint.sh $<TARGET_FILE:protost>)

# Track S: actor message payloads that only the mailbox references must survive
# the collections that run while they are queued. Needs S15 fixed to mean
# anything; the fixture checks that its own ceiling still forces collections.
add_test(NAME cli_actor_payload_gc
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_actor_payload_gc.sh $<TARGET_FILE:protost>)

# S4 regression: a DAP session (run to completion, and a breakpoint stop with
# evaluations) while the debuggee's actors allocate.
add_test(NAME cli_dap_gc
    COMMAND ${PROTOST_SH} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_dap_gc.sh $<TARGET_FILE:protost>)

# The REPL at a real terminal: a pseudo-terminal on Linux and macOS, a console
# of its own on Windows (UTF-8 input, Ctrl-C cancelling the line, a second
# Ctrl-C while blocked ending the process).
if(Python3_Interpreter_FOUND)
    add_test(NAME cli_repl_console
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/cli/test_cli_repl_console.py
                $<TARGET_FILE:protost>)
endif()

if(WIN32)
    # The DAP tests drive protost from a Python client; on Windows `python3`
    # is usually the Microsoft Store stub, so they get the Python CMake found.
    set_tests_properties(cli_dap_session cli_dap_gc cli_dap_output
                         cli_dap_exceptions cli_dap_stepping cli_dap_threads
                         cli_dap_conditions cli_dap_sources PROPERTIES
        ENVIRONMENT "PYTHON=${Python3_EXECUTABLE}")
endif()

# The concurrency CLI tests carry the `tsan` label (see above): actors and
# their stress runs, the GC thread against running and exiting actors, the
# owner lock across actors, signals, and every debugger test. The debugger
# stops worker threads and talks to them from its own thread (the DAP reader,
# or the text prompt), so each DAP session is a concurrency test.
set_tests_properties(cli_actor_unobserved_error cli_callback_error_reported
                     cli_buried_actor_deadlock cli_helped_message_handler_actions
                     cli_scoped_value_one_worker cli_scoped_value_gc cli_scoped_value_wait_in_binding
                     cli_nested_wait_progress cli_capped_wait_parks cli_future_callback_barrier
                     cli_exit_capped_pending cli_late_main_park cli_helping_bounded_turn
                     cli_actor_stress cli_concurrent_first_call
                     cli_gc_shutdown_stress cli_gc_reclaims cli_gc_recursion_reclaims cli_gc_spin_safepoint
                     cli_actor_payload_gc cli_binary_lock cli_sigint
                     cli_debugger cli_repl
                     cli_dap cli_dap_session cli_dap_output cli_dap_exceptions
                     cli_dap_stepping cli_dap_threads cli_dap_conditions
                     cli_dap_sources cli_dap_gc
                     PROPERTIES ${PROTOST_TSAN_TEST_PROPERTIES})
# cli_nested_wait_progress bounds each of its runs with `timeout`; under TSan
# the chain of 5000 (256 workers) needed more than its default 120 s, so the
# bound is raised as the conformance programs' is, and the test's own ctest
# limit with it (the script runs ten cases). Since 0.14.1 (S43) the case takes
# about 11 s under TSan on four CPUs (it took 158 s while capped waits
# polled); the bound stays a hang guard, never a measurement.
if(PROTOST_TSAN)
    set_tests_properties(cli_nested_wait_progress cli_late_main_park PROPERTIES
        ENVIRONMENT_MODIFICATION "TSAN_OPTIONS=set:${PROTOST_TSAN_OPTIONS};NESTED_WAIT_TIMEOUT=set:900"
        TIMEOUT 1800)
endif()

# --- Track 10: Installation packaging ---------------------------------------
# Install RPATH so an installed `bin/protost` finds libprotoCore.so under
# <prefix>/lib without LD_LIBRARY_PATH / DYLD_LIBRARY_PATH (mirrors protoPython).
if(UNIX)
    if(APPLE)
        set_target_properties(protost PROPERTIES
            INSTALL_RPATH "@executable_path/../${CMAKE_INSTALL_LIBDIR}")
    else()
        set_target_properties(protost PROPERTIES
            INSTALL_RPATH "\$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
    endif()
endif()

# The `protost` binary.
install(TARGETS protost
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    COMPONENT protoST)
# Windows: everything protost.exe loads goes next to it, so an installation,
# or the ZIP unpacked anywhere, runs with nothing else on PATH: protoCore's DLL
# (taken from the imported target, so its name may carry a version), the
# OpenSSL DLLs (protoIO itself is linked in statically) with OpenSSL's
# licence, and the MSVC runtime (app-local, through
# InstallRequiredSystemLibraries, so no Visual C++ Redistributable needs to be
# installed first).
if(WIN32)
    if(TARGET ${PROTOCORE_LIBRARY})
        install(FILES "$<TARGET_FILE:${PROTOCORE_LIBRARY}>"
            DESTINATION ${CMAKE_INSTALL_BINDIR}
            COMPONENT protoST)
    endif()
    install(FILES ${PROTOST_OPENSSL_DLLS}
        DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT protoST)
    install(FILES packaging/windows/LICENSE-OpenSSL.txt
        DESTINATION ${CMAKE_INSTALL_DOCDIR}
        COMPONENT protoST)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT protoST)
    include(InstallRequiredSystemLibraries)
endif()

# The standard-library `.st` modules. They are installed to
# <prefix>/share/protoST/lib; the stdlib discovery in src/runtime/STRuntime.cpp
# probes an install-relative <exe>/../share/protoST/lib so an installed
# `bin/protost` resolves `Import from: 'stream'` with no PROTOST_LIB set.
install(DIRECTORY lib/
    DESTINATION ${CMAKE_INSTALL_DATADIR}/protoST/lib
    COMPONENT protoST
    FILES_MATCHING PATTERN "*.st" PATTERN "README.md" PATTERN "00-manifest.txt")

# License and documentation.
install(FILES LICENSE
    DESTINATION ${CMAKE_INSTALL_DOCDIR}
    COMPONENT protoST)
install(DIRECTORY docs/
    DESTINATION ${CMAKE_INSTALL_DOCDIR}
    COMPONENT protoST
    FILES_MATCHING PATTERN "*.md")
# The talks' runnable material, so the demos run from an installed package:
# the programs and their inputs (.st, .feed), the expected outputs (.out), the
# runner scripts (.sh) and the slide PDFs. USE_SOURCE_PERMISSIONS keeps the
# executable bit of the scripts and of the .feed programs (run_demo.sh runs a
# .feed only when it is executable). run_demo.sh writes nothing next to
# itself, so the read-only installed copy works. They go to
# <datadir>/protoST/talks, not the documentation directory: minimized Ubuntu
# images (Docker, cloud) carry `path-exclude=/usr/share/doc/*` in dpkg's
# configuration, and 0.6.3, which installed them there, lost them on such
# systems.
install(DIRECTORY docs/talks/
    DESTINATION ${CMAKE_INSTALL_DATADIR}/protoST/talks
    COMPONENT protoST
    USE_SOURCE_PERMISSIONS
    FILES_MATCHING
        PATTERN "*.st" PATTERN "*.feed" PATTERN "*.out" PATTERN "*.sh"
        PATTERN "*.pdf"
        PATTERN "recordings" EXCLUDE)

# VS Code editor integration (DAP debugger glue), if present.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/editor-integration/vscode")
    install(DIRECTORY editor-integration/vscode
        DESTINATION ${CMAKE_INSTALL_DATADIR}/protoST/editor-integration
        COMPONENT protoST)
endif()

# --- CPack configuration ----------------------------------------------------
set(CPACK_PACKAGE_NAME "protost")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "protoST - a runtime for Smalltalk-syntax programs, with actors, on protoCore")
set(CPACK_PACKAGE_VENDOR "numaes")
set(CPACK_PACKAGE_CONTACT "gamarino@gmail.com")
set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_COMPONENTS_ALL protoST)
set(CPACK_PACKAGE_INSTALL_DIRECTORY "protoST")

# Platform-specific generators.
if(APPLE)
    # macOS drag-and-drop .dmg.
    # UNVERIFIED: configured and reviewed, never built - no macOS host (D-I6).
    set(CPACK_GENERATOR "DragNDrop")
elseif(UNIX)
    # Enable only the generators whose tools are present: cpack aborts the whole
    # run when one of them is missing, which would take the TGZ down with it.
    # Same pattern as protoCore's own CPack block.
    set(CPACK_GENERATOR "TGZ")
    find_program(PROTOST_DPKG_EXECUTABLE dpkg)
    find_program(PROTOST_RPMBUILD_EXECUTABLE rpmbuild)
    if(PROTOST_DPKG_EXECUTABLE)
        list(APPEND CPACK_GENERATOR "DEB")
        message(STATUS "CPack: DEB generator enabled (dpkg found)")
    else()
        message(STATUS "CPack: DEB generator disabled (dpkg not found)")
    endif()
    if(PROTOST_RPMBUILD_EXECUTABLE)
        list(APPEND CPACK_GENERATOR "RPM")
        message(STATUS "CPack: RPM generator enabled (rpmbuild found)")
    else()
        message(STATUS "CPack: RPM generator disabled (rpmbuild not found)")
    endif()
    # protoST links libprotoCore — the package metadata must declare it.
    # protoCore's package is named "protocore" for DEB and "protoCore" for RPM,
    # both pinned in protoCore/CMakeLists.txt rather than inferred from each
    # generator's default casing. Its major version and its soname move
    # together, so the dependency is bounded on both sides.
    set(CPACK_DEBIAN_PACKAGE_NAME "protost")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "gamarino@gmail.com")
    set(CPACK_DEBIAN_PACKAGE_SECTION "interpreters")
    set(CPACK_DEBIAN_PACKAGE_DEPENDS
        "protocore (>= ${PROTOCORE_MIN_VERSION_FULL}), protocore (<< ${PROTOCORE_NEXT_MAJOR})")
    # SHLIBDEPS adds a dependency derived from the binary's own NEEDED
    # entries, because the version range above is not an ABI check on its
    # own: a protoCore in range but built with an older SOVERSION would be
    # accepted by dpkg and then fail at load time (installers-sep2026
    # report, F4). protoCore's package now ships a shlibs file, so
    # dpkg-shlibdeps turns libprotoCore.so.5 into "protocore (>= X.Y.Z)",
    # X.Y.Z being the protoCore the package was built against (the 0.17.5
    # .deb, built against 3.6.2, depends on "protocore (>= 3.6.2)"). It also
    # adds the transitive deps (libc6, libstdc++6, ...).
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_RPM_PACKAGE_NAME "protoST")
    set(CPACK_RPM_PACKAGE_LICENSE "MIT")
    set(CPACK_RPM_PACKAGE_GROUP "Development/Languages")
    set(CPACK_RPM_PACKAGE_REQUIRES
        "protoCore >= ${PROTOCORE_MIN_VERSION_FULL}, protoCore < ${PROTOCORE_NEXT_MAJOR}")
elseif(WIN32)
    # The ZIP always; the NSIS installer only when makensis is found, because
    # cpack aborts the whole run when a generator's tool is missing and would
    # take the ZIP down with it. Both carry protoCore's DLL, the OpenSSL DLLs
    # and the MSVC runtime next to protost.exe (see the install rules above).
    set(CPACK_GENERATOR "ZIP")
    set(_pf86 "ProgramFiles(x86)")
    find_program(PROTOST_MAKENSIS_EXECUTABLE makensis
        HINTS "$ENV{ProgramFiles}/NSIS" "$ENV{${_pf86}}/NSIS")
    unset(_pf86)
    if(PROTOST_MAKENSIS_EXECUTABLE)
        list(APPEND CPACK_GENERATOR "NSIS")
        message(STATUS "CPack: NSIS generator enabled (${PROTOST_MAKENSIS_EXECUTABLE})")
    else()
        message(STATUS "CPack: NSIS generator disabled (makensis not found)")
    endif()
    set(CPACK_NSIS_HELP_LINK "https://github.com/gamarino/protoST")
    set(CPACK_NSIS_PACKAGE_NAME "protoST")
endif()

include(CPack)
