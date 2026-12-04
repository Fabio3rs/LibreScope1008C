add_executable(benchmark_pipeline ${PROJECT_SOURCE_DIR}/tests/benchmark_pipeline.cpp)
add_executable(benchmark_calibration benchmark_calibration.cpp)
target_link_libraries(benchmark_calibration PRIVATE hantek_core)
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
option(LIBRESCOPE_REQUIRE_COMPRESSION_EXP "Fail configure if core experimental compression codecs (zstd/lz4) are missing" OFF)

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(EXP_ZSTD QUIET IMPORTED_TARGET libzstd)
    pkg_check_modules(EXP_LZ4 QUIET IMPORTED_TARGET liblz4)
    pkg_check_modules(EXP_ZLIB QUIET IMPORTED_TARGET zlib)
    pkg_check_modules(EXP_LZMA QUIET IMPORTED_TARGET liblzma)
    pkg_check_modules(EXP_FLAC QUIET IMPORTED_TARGET flac)
endif()

if(TARGET PkgConfig::EXP_ZSTD AND TARGET PkgConfig::EXP_LZ4)
    add_library(librescope_compression_exp STATIC
        ${CMAKE_CURRENT_SOURCE_DIR}/compression/reversible_filters.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compression/codecs.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compression/lsrec_corpus.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compression/columnar_meta.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compression/experimental_containers.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compression/arch_e_v2.cpp
    )
    target_include_directories(librescope_compression_exp PUBLIC ${PROJECT_SOURCE_DIR})
    target_link_libraries(librescope_compression_exp PUBLIC
        hantek_recording
        PkgConfig::EXP_ZSTD
        PkgConfig::EXP_LZ4
    )
    set(exp_opt_defs)
    if(TARGET PkgConfig::EXP_ZLIB)
        target_link_libraries(librescope_compression_exp PUBLIC PkgConfig::EXP_ZLIB)
        list(APPEND exp_opt_defs LIBRESCOPE_EXP_HAS_ZLIB=1)
    else()
        list(APPEND exp_opt_defs LIBRESCOPE_EXP_HAS_ZLIB=0)
    endif()
    if(TARGET PkgConfig::EXP_LZMA)
        target_link_libraries(librescope_compression_exp PUBLIC PkgConfig::EXP_LZMA)
        list(APPEND exp_opt_defs LIBRESCOPE_EXP_HAS_LZMA=1)
    else()
        list(APPEND exp_opt_defs LIBRESCOPE_EXP_HAS_LZMA=0)
    endif()
    if(TARGET PkgConfig::EXP_FLAC)
        target_link_libraries(librescope_compression_exp PUBLIC PkgConfig::EXP_FLAC)
        list(APPEND exp_opt_defs LIBRESCOPE_EXP_HAS_FLAC=1)
    else()
        list(APPEND exp_opt_defs LIBRESCOPE_EXP_HAS_FLAC=0)
    endif()
    target_compile_definitions(librescope_compression_exp PUBLIC ${exp_opt_defs})

    if(WIN32)
        message(STATUS "Skipping benchmark_lsrec_compression on Windows (requires Linux process and storage APIs)")
    else()
        target_sources(librescope_compression_exp PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/compression/bench_suites.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/compression/bench_suites_v2.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/compression/bench_suites_rt.cpp
        )
        add_executable(benchmark_lsrec_compression ${CMAKE_CURRENT_SOURCE_DIR}/benchmark_lsrec_compression.cpp)
        target_link_libraries(benchmark_lsrec_compression PRIVATE librescope_compression_exp)
    endif()
    message(STATUS "Experimental LSREC compression enabled (zstd=${EXP_ZSTD_VERSION}, lz4=${EXP_LZ4_VERSION}, zlib=${EXP_ZLIB_FOUND}, lzma=${EXP_LZMA_FOUND}, flac=${EXP_FLAC_FOUND})")
elseif(LIBRESCOPE_REQUIRE_COMPRESSION_EXP)
    message(FATAL_ERROR "LIBRESCOPE_REQUIRE_COMPRESSION_EXP=ON requires PkgConfig + libzstd and liblz4 (found zstd=${EXP_ZSTD_FOUND}, lz4=${EXP_LZ4_FOUND})")
else()
    message(WARNING "Experimental LSREC compression benchmark skipped: core optional codecs missing (found zstd=${EXP_ZSTD_FOUND}, lz4=${EXP_LZ4_FOUND}). Install libzstd-dev and liblz4-dev or set -DLIBRESCOPE_BUILD_BENCHMARKS=OFF.")
endif()
