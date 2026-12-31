add_executable(protost_unit_tests
    unit/test_sanity.cpp
)
target_include_directories(protost_unit_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
)
target_link_libraries(protost_unit_tests PRIVATE
    protost_warnings
    Catch2::Catch2WithMain
    protost_frontend
    protost_runtime
    ${PROTOCORE_LIBRARY}
)
target_sources(protost_unit_tests PRIVATE
    unit/test_lexer.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_instvar_groups.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_ivar_modifiers.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_instance_templates.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_values_no_mutables.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_value_classes.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_value_collections.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_sealed_captures.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_parser.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_ast_printer.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_venv.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_bytecode_module.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_compiler.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_execution_engine.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_bootstrap.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_debugger.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_worker_thread.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_line_mapping.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_wide_operands.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_dap_transport.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_non_local_return.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_exceptions.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_scoped_bindings.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_unified_exceptions.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_closure_capture.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_collections.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_conformance_fixes.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_mnt_b1_fixes.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_mnt_b2_fixes.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_mnt_c_numbers.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_t4b_math.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_t3b_mixins.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_t3c_addbehavior.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_t5a_interop.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_cross_runtime_provider.cpp
    unit/test_guest_runtime.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_cross_runtime_send.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_ready_stack.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_actor_mailbox_gc.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_gc_cycle.cpp
    unit/test_transient_pin.cpp
    unit/test_foreign_frame_context.cpp
    unit/test_k18_module_entry.cpp
    unit/test_k18_reentry.cpp
    unit/test_k20_embedder_boundary.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_hashed_collections.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_heap_policy.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_timer_service.cpp
    unit/test_capped_park.cpp
)
target_sources(protost_unit_tests PRIVATE
    unit/test_list_index.cpp
    unit/test_digest_runner.cpp
    unit/test_protoio_errors.cpp
    unit/test_binfile_guard.cpp
    unit/test_primitive_methods.cpp
    unit/test_block_code.cpp
)
# The protoIO error cases synthesize protoio::Error values; the digest and
# BinaryFile guard cases call protoio::digest and protoio::file.
target_link_libraries(protost_unit_tests PRIVATE protoIO::protoio)
if(WIN32)
    # UTF-8 process code page: the test names CTest passes on the command line
    # (several contain an em dash) reach Catch2 as the UTF-8 it listed.
    target_sources(protost_unit_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/windows/utf8.manifest)
endif()
target_compile_definitions(protost_unit_tests PRIVATE
    PROTOST_FIXTURES_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures"
)
if(WIN32)
    # Discover the test cases with their names read as UTF-8 (see
    # cmake/CatchAddTestsUtf8.cmake.in); elsewhere Catch2's own script runs.
    set(PROTOST_CATCH_ADD_TESTS_SCRIPT "${_CATCH_DISCOVER_TESTS_SCRIPT}")
    configure_file(${CMAKE_SOURCE_DIR}/cmake/CatchAddTestsUtf8.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/CatchAddTestsUtf8.cmake @ONLY)
    set(_CATCH_DISCOVER_TESTS_SCRIPT ${CMAKE_CURRENT_BINARY_DIR}/CatchAddTestsUtf8.cmake)
endif()
# Each TEST_CASE is a ctest test of its own, run in its own process, so that
# a case cannot depend on state another left behind (the environment, the
# working directory, process-wide registries). The binary also passes run
# whole in one process, each case constructing and destroying its own runtime
# (KNOWN_ISSUES K1; until 0.10.0 six cases failed that way and the F5 v2 UMD
# cases read freed bytecode, which could corrupt the heap). Many cases call
# setenv("STPATH", ...) in-process; that is safe only because no runtime
# outlives its case, so no worker thread that could read the environment is
# alive when a case starts or ends. Keep it that way: a case must not leave a
# runtime (or any thread) behind.
# Every unit case carries the `tsan` label (PROTOST_TSAN_TEST_PROPERTIES,
# defined in the top-level CMakeLists.txt): the runtime's threads, the
# scheduler, the GC root discipline and the BinaryFile guard are exercised
# there.
catch_discover_tests(protost_unit_tests PROPERTIES ${PROTOST_TSAN_TEST_PROPERTIES})
# S3's case once more with the engine's safepoint hook disabled (it is read at
# static initialisation, so it takes a process of its own): the witness that
# without the hook an allocation-free loop holds a requested collection.
add_test(NAME "S3: an allocation-free loop does not stall a collection (hook disabled)"
    COMMAND protost_unit_tests "S3: an allocation-free loop does not stall a collection")
set_tests_properties("S3: an allocation-free loop does not stall a collection (hook disabled)"
    PROPERTIES ENVIRONMENT "PROTOST_NO_GC_SAFEPOINT=1" ${PROTOST_TSAN_TEST_PROPERTIES})
# The cells-per-operation case ([.], hidden from discovery) runs only here,
# with protoCore's per-context handover threshold at its maximum, so that no
# safepoint can zero ProtoContext::allocatedCellsCount inside a measured send;
# the case REQUIREs that threshold and fails without it.
add_test(NAME "ValueCollections: cells per operation"
    COMMAND protost_unit_tests "ValueCollections: cells per operation")
set_tests_properties("ValueCollections: cells per operation"
    PROPERTIES ENVIRONMENT "PROTOCORE_GC_CONTEXT_THRESHOLD=4294967295" ${PROTOST_TSAN_TEST_PROPERTIES})
# The same guard for the cost of replaceFrom:to:with: (slices, no per-element
# copy, no mutable).
add_test(NAME "Collections: replaceFrom:to:with: cells and mutables"
    COMMAND protost_unit_tests "Collections: replaceFrom:to:with: cells and mutables")
set_tests_properties("Collections: replaceFrom:to:with: cells and mutables"
    PROPERTIES ENVIRONMENT "PROTOCORE_GC_CONTEXT_THRESHOLD=4294967295" ${PROTOST_TSAN_TEST_PROPERTIES})

# --- conformance suite (Track 6, slice 2) --------------------------------
# A defensible suite derived from docs/LANGUAGE.md. Every tests/conformance/
# **/*.st program is registered as one CTest case, run black-box through the
# protost binary by run_conformance.sh. Module-helper files prefixed with `_`
# are importable libraries, not standalone tests, and are excluded.
file(GLOB_RECURSE PROTOST_CONFORMANCE_FILES
    CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/conformance/*.st")
foreach(conf_file ${PROTOST_CONFORMANCE_FILES})
    get_filename_component(conf_name "${conf_file}" NAME)
    string(SUBSTRING "${conf_name}" 0 1 conf_first)
    if(conf_first STREQUAL "_")
        continue()
    endif()
    file(RELATIVE_PATH conf_rel
        "${CMAKE_CURRENT_SOURCE_DIR}/conformance" "${conf_file}")
    add_test(NAME "conformance/${conf_rel}"
        COMMAND ${PROTOST_SH} ${CMAKE_CURRENT_SOURCE_DIR}/conformance/run_conformance.sh
                $<TARGET_FILE:protost>
                "${conf_file}")
    # run_conformance.sh exits 77 for a program that reports "SKIP: <reason>".
    set_tests_properties("conformance/${conf_rel}" PROPERTIES SKIP_RETURN_CODE 77)
    # The `tsan` label: every actor program, every BinaryFile program, and
    # any other program that starts work on another thread (an actor, a
    # Future, an Atom, a timer).
    file(READ "${conf_file}" conf_text)
    if(conf_rel MATCHES "^10-actors/" OR conf_name MATCHES "^binfile_"
       OR conf_text MATCHES "asActor|asHighPriorityActor|Future|Atom|after:|within:|waitWithin:")
        set_tests_properties("conformance/${conf_rel}" PROPERTIES ${PROTOST_TSAN_TEST_PROPERTIES})
        if(PROTOST_TSAN)
            set_tests_properties("conformance/${conf_rel}" PROPERTIES
                ENVIRONMENT_MODIFICATION "${PROTOST_TSAN_CONFORMANCE_ENV}")
        endif()
    endif()
endforeach()
unset(conf_text)

# --- examples smoke layer (Track 9) --------------------------------------
# The examples/ tree (docs(examples): comprehensive runnable example set) is
# also a smoke layer: every example carries an "EXPECT: <text>" directive on
# its first line, so the conformance runner verifies it black-box exactly as
# it does a conformance test. Module-helper files prefixed with `_` are
# importable libraries, not standalone examples, and are excluded.
file(GLOB_RECURSE PROTOST_EXAMPLE_FILES
    CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/examples/*.st")
foreach(ex_file ${PROTOST_EXAMPLE_FILES})
    get_filename_component(ex_name "${ex_file}" NAME)
    string(SUBSTRING "${ex_name}" 0 1 ex_first)
    if(ex_first STREQUAL "_")
        continue()
    endif()
    file(RELATIVE_PATH ex_rel "${CMAKE_SOURCE_DIR}/examples" "${ex_file}")
    add_test(NAME "examples/${ex_rel}"
        COMMAND ${PROTOST_SH} ${CMAKE_CURRENT_SOURCE_DIR}/conformance/run_conformance.sh
                $<TARGET_FILE:protost>
                "${ex_file}")
endforeach()

# --- documentation examples ------------------------------------------------
# Every example in the documents below that states its result is run and
# checked (tests/docs/run_doc_snippets.py; conventions at the top of it).
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    set(PROTOST_DOC_FILES README.md docs/LANGUAGE.md docs/TUTORIAL.md
        examples/README.md lib/README.md docs/INTEROP.md)
    file(GLOB PROTOST_TUTORIAL_CHAPTERS CONFIGURE_DEPENDS
        RELATIVE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/docs/tutorial/*.md")
    list(APPEND PROTOST_DOC_FILES ${PROTOST_TUTORIAL_CHAPTERS})
    foreach(doc_rel ${PROTOST_DOC_FILES})
        add_test(NAME "docs/${doc_rel}"
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/docs/run_doc_snippets.py
                    --root ${CMAKE_SOURCE_DIR} --lib ${CMAKE_SOURCE_DIR}/lib
                    $<TARGET_FILE:protost> ${CMAKE_SOURCE_DIR}/${doc_rel})
        if(WIN32)
            set_tests_properties("docs/${doc_rel}" PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_append:${PROTOST_POSIX_TOOLS}")
        endif()
    endforeach()
    # The bytecode listings of docs/VM.md are real `protost --disasm` output:
    # each docs/vm-examples/*.st is disassembled and compared with its golden
    # .txt file and with VM.md's copy (docs/vm-examples/disasm_examples.py).
    add_test(NAME docs/vm-examples
        COMMAND ${Python3_EXECUTABLE} -I
                ${CMAKE_SOURCE_DIR}/docs/vm-examples/disasm_examples.py
                $<TARGET_FILE:protost> --check)
    set_tests_properties(docs/vm-examples PROPERTIES TIMEOUT 300)
    add_test(NAME docs/selftest
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/docs/test_run_doc_snippets.py
                $<TARGET_FILE:protost> --lib ${CMAKE_SOURCE_DIR}/lib)
endif()

# --- native UMD modules (protoCore 3.0.0 unified exceptions) ----------------
# tests/umd/*.st import protoCore's example geometry module, a ModuleProvider
# in its own shared library (protoCore/examples/exceptions/), and catch the
# error types it defines. The protost binary has no plug-in loader, so they run
# through protost_umd_host (tests/umd/umd_host.cpp), which links the library,
# registers the provider and adds it to the resolution chain. The library is
# looked for in the protoCore build protoST links against; name it with
# -DPROTOCORE_EXAMPLE_GEOMETRY_LIBRARY=<path> and
# -DPROTOCORE_EXAMPLE_GEOMETRY_INCLUDE_DIR=<dir holding geometry_module/>.
set(_protoCore_tree "${CMAKE_SOURCE_DIR}/../protoCore")
find_library(PROTOCORE_EXAMPLE_GEOMETRY_LIBRARY NAMES protocore_example_geometry
    PATHS "${PROTOCORE_LIB_DIR}/examples/exceptions"
          "${_protoCore_tree}/build_release/examples/exceptions"
    NO_DEFAULT_PATH)
find_path(PROTOCORE_EXAMPLE_GEOMETRY_INCLUDE_DIR geometry_module/GeometryModule.h
    PATHS "${_protoCore_tree}/examples/exceptions" NO_DEFAULT_PATH)
unset(_protoCore_tree)
if(PROTOCORE_EXAMPLE_GEOMETRY_LIBRARY AND PROTOCORE_EXAMPLE_GEOMETRY_INCLUDE_DIR)
    add_executable(protost_umd_host umd/umd_host.cpp)
    target_include_directories(protost_umd_host PRIVATE
        ${CMAKE_SOURCE_DIR}/include ${CMAKE_SOURCE_DIR}/src
        ${PROTOCORE_EXAMPLE_GEOMETRY_INCLUDE_DIR})
    target_link_libraries(protost_umd_host PRIVATE
        protost_warnings protost_frontend protost_runtime ${PROTOCORE_LIBRARY}
        ${PROTOCORE_EXAMPLE_GEOMETRY_LIBRARY})
    get_filename_component(_geometry_dir "${PROTOCORE_EXAMPLE_GEOMETRY_LIBRARY}" DIRECTORY)
    set_target_properties(protost_umd_host PROPERTIES BUILD_RPATH "${_geometry_dir};${PROTOCORE_LIB_DIR}")
    unset(_geometry_dir)
    file(GLOB PROTOST_UMD_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/umd/*.st")
    foreach(umd_file ${PROTOST_UMD_FILES})
        get_filename_component(umd_name "${umd_file}" NAME)
        add_test(NAME "umd/${umd_name}"
            COMMAND ${PROTOST_SH} ${CMAKE_CURRENT_SOURCE_DIR}/conformance/run_conformance.sh
                    $<TARGET_FILE:protost_umd_host> "${umd_file}")
    endforeach()
else()
    message(STATUS "protoST: protoCore's example geometry module was not found; "
                   "the umd/ tests (foreign error types) are not built")
endif()
