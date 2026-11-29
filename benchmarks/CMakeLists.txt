add_executable(benchmark_pipeline ${PROJECT_SOURCE_DIR}/tests/benchmark_pipeline.cpp)
target_compile_definitions(benchmark_pipeline PRIVATE
    LIBRESCOPE_BENCH_COMPILER="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
    LIBRESCOPE_BENCH_CONFIG="$<CONFIG>"
    LIBRESCOPE_BENCH_OS="${CMAKE_SYSTEM_NAME}"
    LIBRESCOPE_BENCH_ARCH="${CMAKE_SYSTEM_PROCESSOR}")
target_link_libraries(benchmark_pipeline PRIVATE hantek_recording)
if(WIN32)
    target_link_libraries(benchmark_pipeline PRIVATE psapi)
endif()

add_executable(benchmark_recording ${PROJECT_SOURCE_DIR}/tools/benchmark_recording.cpp)
target_link_libraries(benchmark_recording PRIVATE hantek_recording)
if(WIN32)
    target_link_libraries(benchmark_recording PRIVATE psapi)
endif()

if(TARGET hantek_quick_frontend)
    add_executable(benchmark_renderer ${PROJECT_SOURCE_DIR}/tests/benchmark_renderer.cpp)
    target_link_libraries(benchmark_renderer PRIVATE hantek_core Qt${QT_VERSION_MAJOR}::Quick Qt${QT_VERSION_MAJOR}::Qml)
endif()

if(TARGET hantek_acquisition_client)
    add_executable(librescope_ipc_bench ${PROJECT_SOURCE_DIR}/tools/librescope_ipc_bench.cpp)
    target_include_directories(librescope_ipc_bench PRIVATE ${PROJECT_SOURCE_DIR}/tools)
    target_link_libraries(librescope_ipc_bench PRIVATE hantek_acquisition_client)
    if(WIN32)
        target_link_libraries(librescope_ipc_bench PRIVATE psapi)
    endif()
endif()

if(BUILD_TESTING)
    add_test(NAME TestBenchmarkPipeline COMMAND benchmark_pipeline)
    add_test(NAME TestBenchmarkPipelineRaw16
        COMMAND benchmark_pipeline --channels 8 --raw16 --no-replay-cache --sync-on-close)
    set_tests_properties(TestBenchmarkPipeline TestBenchmarkPipelineRaw16
        PROPERTIES TIMEOUT 30 LABELS benchmark)
    if(ENABLE_SANITIZERS)
        set_tests_properties(TestBenchmarkPipeline TestBenchmarkPipelineRaw16 PROPERTIES TIMEOUT 600)
    endif()
    if(TARGET benchmark_renderer)
        add_test(NAME TestBenchmarkRenderer COMMAND benchmark_renderer WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        set_tests_properties(TestBenchmarkRenderer PROPERTIES TIMEOUT 15 LABELS benchmark)
    endif()
endif()

# Optional experimental LSREC compression feasibility study benchmark & tests
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(EXP_ZSTD QUIET IMPORTED_TARGET libzstd)
    pkg_check_modules(EXP_LZ4 QUIET IMPORTED_TARGET liblz4)
    pkg_check_modules(EXP_ZLIB QUIET IMPORTED_TARGET zlib)
    pkg_check_modules(EXP_LZMA QUIET IMPORTED_TARGET liblzma)
    pkg_check_modules(EXP_FLAC QUIET IMPORTED_TARGET flac)
endif()

if(TARGET PkgConfig::EXP_ZSTD AND TARGET PkgConfig::EXP_LZ4 AND
   TARGET PkgConfig::EXP_ZLIB AND TARGET PkgConfig::EXP_LZMA AND TARGET PkgConfig::EXP_FLAC)
    add_library(librescope_compression_exp STATIC
        ${CMAKE_CURRENT_SOURCE_DIR}/compression/reversible_filters.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compression/codecs.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compression/lsrec_corpus.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compression/experimental_containers.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compression/bench_suites.cpp
    )
    target_include_directories(librescope_compression_exp PUBLIC ${PROJECT_SOURCE_DIR})
    target_link_libraries(librescope_compression_exp PUBLIC
        hantek_recording
        PkgConfig::EXP_ZSTD
        PkgConfig::EXP_LZ4
        PkgConfig::EXP_ZLIB
        PkgConfig::EXP_LZMA
        PkgConfig::EXP_FLAC
    )

    add_executable(benchmark_lsrec_compression ${CMAKE_CURRENT_SOURCE_DIR}/benchmark_lsrec_compression.cpp)
    target_link_libraries(benchmark_lsrec_compression PRIVATE librescope_compression_exp)
else()
    message(STATUS "Experimental LSREC compression benchmark skipped (optional codecs libzstd/liblz4/zlib/liblzma/flac not all found)")
endif()
