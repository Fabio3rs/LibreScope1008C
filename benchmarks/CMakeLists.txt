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
