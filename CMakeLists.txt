cmake_minimum_required(VERSION 3.20)
project(Hantek1008c VERSION 1.0.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENABLE_SANITIZERS "Instrument LibreScope and its tests with available sanitizers" OFF)
if(ENABLE_SANITIZERS)
    include(cmake/Sanitizers.cmake)
endif()

# Compiler & Linker options
if (MSVC)
    add_compile_options(/W4 /permissive- /utf-8)
    add_compile_definitions(NOMINMAX)
else()
    add_compile_options(-Wall -Wextra)
endif()

# Win32 callers guarantee only four-byte alignment. GCC 16's i686 default
# can also place local chrono objects on four-byte boundaries despite their
# eight-byte requirement. Realign our frames while accepting Win32 callers.
if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND
   CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16 AND CMAKE_CXX_SIZEOF_DATA_PTR EQUAL 4)
    include(CheckCXXSourceCompiles)
    check_cxx_source_compiles("#ifndef __i386__
#error wrong target
#endif
int main() {}" LIBRESCOPE_I386)
    if(LIBRESCOPE_I386)
        add_compile_options(-mincoming-stack-boundary=2 -mpreferred-stack-boundary=4)
    endif()
endif()

# LIBUSB_ROOT points to an extracted official Windows binary release.
set(LIBUSB_ROOT "" CACHE PATH "Directory containing the libusb Windows SDK")
if(WIN32 AND NOT LIBUSB_ROOT AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libusb-1.0.30")
    set(LIBUSB_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/libusb-1.0.30")
endif()

if(WIN32 AND (MINGW OR MSVC) AND LIBUSB_ROOT)
    # The USB consumers are C++ targets. CMake's generic pointer size can
    # reflect the C compiler when a different MinGW installation is selected.
    if (NOT CMAKE_CXX_SIZEOF_DATA_PTR MATCHES "^[48]$")
        message(FATAL_ERROR "Cannot determine the C++ target architecture for the Windows libusb SDK")
    endif()
    math(EXPR usb_bits "${CMAKE_CXX_SIZEOF_DATA_PTR} * 8")
    if(MSVC)
        set(usb_sdk "${LIBUSB_ROOT}/VS2022/MS${usb_bits}")
        set(usb_import_lib "${usb_sdk}/dll/libusb-1.0.lib")
    else()
        set(usb_sdk "${LIBUSB_ROOT}/MinGW${usb_bits}")
        set(usb_import_lib "${usb_sdk}/static/libusb-1.0.dll.a")
    endif()
    set(usb_dll "${usb_sdk}/dll/libusb-1.0.dll")
    if(NOT EXISTS "${usb_import_lib}")
        message(FATAL_ERROR "Missing libusb import library: ${usb_import_lib}")
    endif()
    add_library(libusb SHARED IMPORTED)
    set_target_properties(libusb PROPERTIES
        IMPORTED_IMPLIB "${usb_import_lib}"
        IMPORTED_LOCATION "${usb_dll}"
        INTERFACE_INCLUDE_DIRECTORIES "${LIBUSB_ROOT}/include")
    set(usb_runtime_files "${usb_dll}")
    get_filename_component(compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    foreach(name libstdc++-6.dll libwinpthread-1.dll libgcc_s_seh-1.dll libgcc_s_dw2-1.dll libgcc_s_sjlj-1.dll)
        if(EXISTS "${compiler_bin}/${name}")
            list(APPEND usb_runtime_files "${compiler_bin}/${name}")
        endif()
    endforeach()
    foreach(runtime IN LISTS usb_runtime_files)
        get_filename_component(dll_name "${runtime}" NAME)
        configure_file("${runtime}" "${CMAKE_CURRENT_BINARY_DIR}/${dll_name}" COPYONLY)
        foreach(config IN LISTS CMAKE_CONFIGURATION_TYPES)
            configure_file("${runtime}" "${CMAKE_CURRENT_BINARY_DIR}/${config}/${dll_name}" COPYONLY)
        endforeach()
    endforeach()
else()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SYSTEM_USB QUIET IMPORTED_TARGET libusb-1.0)
    endif()
    if(TARGET PkgConfig::SYSTEM_USB)
        add_library(libusb ALIAS PkgConfig::SYSTEM_USB)
    else()
        find_path(usb_include_dir libusb.h PATH_SUFFIXES libusb-1.0 REQUIRED)
        find_library(usb_library NAMES usb-1.0 libusb-1.0 REQUIRED)
        add_library(libusb UNKNOWN IMPORTED)
        set_target_properties(libusb PROPERTIES IMPORTED_LOCATION "${usb_library}"
            INTERFACE_INCLUDE_DIRECTORIES "${usb_include_dir}")
    endif()
endif()

include_directories("${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/include")
find_package(Threads REQUIRED)

# Core static library
add_library(hantek_core STATIC
    src/backends/simulated_device.cpp
    src/automotive/preset_database.cpp
    src/automotive/ignition_analyzer.cpp
    src/automotive/catalog.cpp
    src/automotive/automotive_analyzer.cpp
    src/dsp/fft_processor.cpp
    src/dsp/math_channel.cpp
    src/dsp/xy_plot.cpp
    src/dsp/cursor_system.cpp
    src/dsp/reference_trace.cpp
    src/generator/digital_pattern_model.cpp
    src/generator/pattern_editor.cpp
    src/storage/session_document.cpp
    src/storage/scope_set.cpp
    src/storage/scope_drc.cpp
    vendor/json11/json11.cpp
)
target_include_directories(hantek_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(hantek_core PUBLIC Threads::Threads)

# Recording & Headless Datalogging static library
add_library(hantek_recording STATIC
    src/recording/capture_writer.cpp
    src/recording/capture_reader.cpp
    src/recording/session_telemetry.cpp
    src/recording/capture_recovery.cpp
    src/recording/rotating_capture_writer.cpp
    src/recording/indexed_capture_reader.cpp
    src/recording/streaming_exporter.cpp
)
target_include_directories(hantek_recording PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(hantek_recording PUBLIC hantek_core)

# USB backend library
add_library(hantek_usb STATIC src/backends/usb_device.cpp)
target_include_directories(hantek_usb PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(hantek_usb PUBLIC libusb Threads::Threads)

# Executables (CLI e Validador)
add_executable(amr_validator tools/amr_validator.cpp)
target_link_libraries(amr_validator PRIVATE hantek_core)

add_executable(hantek_cli tools/hantek_cli.cpp)
target_link_libraries(hantek_cli PRIVATE hantek_core hantek_usb)

# Headless Acquisition & Datalogging Daemon
add_executable(librescope_acqd tools/librescope_acqd.cpp)
target_link_libraries(librescope_acqd PRIVATE hantek_core hantek_recording hantek_usb)

# Standalone Capture Recovery Tool
add_executable(librescope_recovery tools/librescope_recovery.cpp)
target_link_libraries(librescope_recovery PRIVATE hantek_core hantek_recording)

# Standalone Capture Exporter Tool
add_executable(librescope_export tools/librescope_export.cpp)
target_link_libraries(librescope_export PRIVATE hantek_core hantek_recording)

# Portable Multi-Layer USB Diagnostic Doctor (G38)
add_executable(librescope_doctor tools/librescope_doctor.cpp)
target_link_libraries(librescope_doctor PRIVATE hantek_core hantek_usb)
if(WIN32)
    target_link_libraries(librescope_doctor PRIVATE setupapi cfgmgr32)
    add_executable(librescope_driver tools/librescope_driver.cpp)
    target_link_libraries(librescope_driver PRIVATE setupapi cfgmgr32)
endif()
# Differential probes for vendor PE32 DLLs. They load the DLLs at run time
# from user-supplied paths and are never installed.
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    add_executable(vendor_meas_probe tools/vendor_meas_probe.cpp)
    add_executable(vendor_fft_probe tools/vendor_fft_probe.cpp)
    target_link_libraries(vendor_fft_probe PRIVATE hantek_core)
endif()

add_library(librescope_local_server STATIC
    src/service/acquisition_options.cpp
    src/service/acquisition_run.cpp
    src/service/acquisition_session.cpp
    src/service/acquisition_session_generator.cpp
    src/service/acquisition_session_history.cpp
    src/service/preview_encoder.cpp
    src/service/rpc_server.cpp)
target_link_libraries(librescope_local_server PRIVATE hantek_core hantek_recording hantek_usb)
target_link_libraries(librescope_acqd PRIVATE librescope_local_server)
if(WIN32)
    target_sources(librescope_local_server PRIVATE src/service/local_windows.cpp)
    target_link_libraries(librescope_local_server PRIVATE advapi32)
    if(MINGW)
        target_link_options(hantek_cli PRIVATE -municode)
        target_link_options(librescope_acqd PRIVATE -municode)
        target_link_options(librescope_recovery PRIVATE -municode)
        target_link_options(librescope_export PRIVATE -municode)
    endif()
else()
    target_sources(librescope_local_server PRIVATE src/service/local_unix.cpp)
endif()

option(LIBRESCOPE_BUILD_GUI "Build optional Qt frontends when Qt is available" ON)
if(LIBRESCOPE_BUILD_GUI)
    find_package(QT NAMES Qt6 Qt5 COMPONENTS Widgets Quick Qml QuickControls2 QUIET)
endif()
if (LIBRESCOPE_BUILD_GUI AND QT_FOUND)
    set(CMAKE_AUTOMOC ON)
    set(CMAKE_AUTORCC ON)
    set(CMAKE_AUTOUIC ON)
    find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Widgets Network REQUIRED)
    find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Quick Qml QuickControls2 Concurrent QUIET)
    message(STATUS "Found Qt ${QT_VERSION_MAJOR} (${QT_VERSION})")

    # Qt client of the acquisition service RPC (no GUI dependency).
    add_library(hantek_acquisition_client STATIC
        include/hantek/presentation/acquisition_client.hpp
        src/presentation/acquisition_client.cpp
        include/hantek/presentation/service_link.hpp
        src/presentation/service_link.cpp
        include/hantek/presentation/remote_view.hpp
        src/presentation/remote_view.cpp)
    target_link_libraries(hantek_acquisition_client PUBLIC hantek_core Qt${QT_VERSION_MAJOR}::Network)

    if (TARGET Qt${QT_VERSION_MAJOR}::Concurrent)
        add_library(hantek_presentation STATIC
            include/hantek/presentation/oscilloscope_controller.hpp
            include/hantek/storage/report_generator.hpp
            src/presentation/oscilloscope_controller.cpp
        src/presentation/oscilloscope_controller_service.cpp
        src/presentation/oscilloscope_controller_replay.cpp
        src/presentation/oscilloscope_controller_analysis.cpp
        src/presentation/oscilloscope_controller_generator.cpp
        src/presentation/oscilloscope_controller_session.cpp
        include/hantek/presentation/spectrum_engine.hpp
        src/presentation/spectrum_engine.cpp
        include/hantek/presentation/math_engine.hpp
        src/presentation/math_engine.cpp
        include/hantek/presentation/channel_window.hpp
        include/hantek/presentation/xy_engine.hpp
        src/presentation/xy_engine.cpp
        include/hantek/presentation/cursor_engine.hpp
        include/hantek/presentation/reference_store.hpp
        include/hantek/presentation/reference_channel.hpp
        include/hantek/presentation/interface_preferences.hpp
        include/hantek/presentation/recording_settings.hpp
        include/hantek/presentation/replay_session.hpp
        include/hantek/presentation/automotive_diagnostics.hpp
        include/hantek/presentation/session_sections.hpp
        src/presentation/session_sections.cpp
        src/presentation/automotive_diagnostics.cpp
        src/presentation/replay_session.cpp
        src/presentation/interface_preferences.cpp
        src/presentation/reference_channel.cpp
        include/hantek/presentation/generator_output.hpp
        src/presentation/generator_output.cpp
        src/presentation/cursor_engine.cpp
        include/hantek/presentation/replay_frames.hpp
        include/hantek/presentation/replay_state.hpp
        include/hantek/presentation/generator_controller.hpp
        src/presentation/generator_controller.cpp
        src/presentation/replay_frames.cpp
            src/storage/report_generator.cpp
        )
        target_link_libraries(hantek_presentation PUBLIC
            hantek_core hantek_recording hantek_usb hantek_acquisition_client
            Qt${QT_VERSION_MAJOR}::Gui Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Concurrent
        )
    endif()

    # IPC benchmark: same request/decoding load as the Qt client, against librescope_acqd --serve.
    add_executable(librescope_ipc_bench tools/librescope_ipc_bench.cpp)
    target_include_directories(librescope_ipc_bench PRIVATE tools)
    target_link_libraries(librescope_ipc_bench PRIVATE hantek_acquisition_client)
    if(WIN32)
        target_link_libraries(librescope_ipc_bench PRIVATE psapi)
    endif()

    # 1. Frontend Qt Widgets (Legado preservado)
    add_executable(hantek_gui
        ui/main.cpp
        ui/main_window.cpp
        ui/waveform_view.cpp
    )
    target_link_libraries(hantek_gui PRIVATE
        hantek_core
        hantek_usb
        Qt${QT_VERSION_MAJOR}::Widgets
    )

    add_executable(test_gui_smoke
        tests/test_gui_smoke.cpp
        ui/main_window.cpp
        ui/waveform_view.cpp
    )
    target_link_libraries(test_gui_smoke PRIVATE
        hantek_core
        hantek_usb
        Qt${QT_VERSION_MAJOR}::Widgets
    )

    # 2. Frontend Qt Quick / QML com Scene Graph Acelerado
    if (Qt${QT_VERSION_MAJOR}Quick_FOUND AND Qt${QT_VERSION_MAJOR}Qml_FOUND AND TARGET Qt${QT_VERSION_MAJOR}::Concurrent)
        message(STATUS "Configuring Qt Quick Scene Graph frontend (hantek_quick)")

        set(QUICK_FRONTEND_SOURCES
            qml/waveform_scenegraph_item.hpp
            qml/generator_scenegraph_item.hpp
            qml/waveform_scenegraph_item.cpp
            qml/generator_scenegraph_item.cpp
            qml/qml.qrc
        )

        add_executable(hantek_quick
            qml/main.cpp
            ${QUICK_FRONTEND_SOURCES}
        )
        target_link_libraries(hantek_quick PRIVATE
            hantek_presentation
            Qt${QT_VERSION_MAJOR}::Quick
            Qt${QT_VERSION_MAJOR}::Qml
        )
        if (TARGET Qt${QT_VERSION_MAJOR}::QuickControls2)
            target_link_libraries(hantek_quick PRIVATE Qt${QT_VERSION_MAJOR}::QuickControls2)
        endif()

        add_executable(test_quick_smoke
            tests/test_quick_smoke.cpp
            ${QUICK_FRONTEND_SOURCES}
        )
        target_link_libraries(test_quick_smoke PRIVATE
            hantek_presentation
            Qt${QT_VERSION_MAJOR}::Quick
            Qt${QT_VERSION_MAJOR}::Qml
        )
        find_package(Qt${QT_VERSION_MAJOR} QUIET COMPONENTS Test)
        if (TARGET Qt${QT_VERSION_MAJOR}::Test)
            target_link_libraries(test_quick_smoke PRIVATE Qt${QT_VERSION_MAJOR}::Test)
        endif()
        if (TARGET Qt${QT_VERSION_MAJOR}::QuickControls2)
            target_link_libraries(test_quick_smoke PRIVATE Qt${QT_VERSION_MAJOR}::QuickControls2)
        endif()

        # Benchmark: QPainter vs. QSGGeometry Scene Graph
        add_executable(benchmark_renderer tests/benchmark_renderer.cpp)
        target_link_libraries(benchmark_renderer PRIVATE hantek_core)
    endif()
endif()

# Synthetic pipeline stages also run in headless builds.
add_executable(benchmark_pipeline tests/benchmark_pipeline.cpp)
target_compile_definitions(benchmark_pipeline PRIVATE
    LIBRESCOPE_BENCH_COMPILER="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
    LIBRESCOPE_BENCH_CONFIG="$<CONFIG>"
    LIBRESCOPE_BENCH_OS="${CMAKE_SYSTEM_NAME}"
    LIBRESCOPE_BENCH_ARCH="${CMAKE_SYSTEM_PROCESSOR}")
target_link_libraries(benchmark_pipeline PRIVATE hantek_recording)
if (WIN32)
    target_link_libraries(benchmark_pipeline PRIVATE psapi)
endif()

# Testing
enable_testing()
if (TARGET librescope_driver)
    add_test(NAME TestWindowsDriverSelectionGuards
        COMMAND ${CMAKE_COMMAND} -DDRIVER=$<TARGET_FILE:librescope_driver>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_windows_driver_selection.cmake)
    set_tests_properties(TestWindowsDriverSelectionGuards PROPERTIES TIMEOUT 10)
endif()
add_test(NAME TestDoctorPassive
    COMMAND ${CMAKE_COMMAND} -DDOCTOR=$<TARGET_FILE:librescope_doctor>
        -DCLI=$<TARGET_FILE:hantek_cli>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_doctor_passive.cmake)
set_tests_properties(TestDoctorPassive PROPERTIES TIMEOUT 10)

# Exercise replay and preset loading in a build-local copy of the expected layout.
# Each file contains the same synthetic 16-sample triangle wave.
set(replay_test_dir "${CMAKE_CURRENT_BINARY_DIR}/replay-tests")
foreach(sample AM_ACTUATORS_CCSV AM_IGNITION_S_SDPL)
    configure_file(tests/fixtures/triangle.amr
        "${replay_test_dir}/Hantek1008C/Auto/wfm/${sample}.amr" COPYONLY)
endforeach()

add_executable(test_amr tests/test_amr_parser.cpp)
target_link_libraries(test_amr PRIVATE hantek_core)
add_test(NAME TestAmrParser COMMAND test_amr WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_simulated tests/test_simulated_device.cpp)
target_link_libraries(test_simulated PRIVATE hantek_core)
add_test(NAME TestSimulatedDevice COMMAND test_simulated WORKING_DIRECTORY "${replay_test_dir}")

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr")
    add_test(NAME TestSimulatedVendorReplay COMMAND test_simulated WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

add_executable(test_proto tests/test_protocol.cpp)
target_link_libraries(test_proto PRIVATE hantek_core)
add_test(NAME TestProtocol COMMAND test_proto WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_rpc_wire tests/test_rpc_wire.cpp)
target_include_directories(test_rpc_wire PRIVATE include)
add_test(NAME TestRpcWire COMMAND test_rpc_wire)

add_executable(test_json_locale tests/test_json_locale.cpp)
target_link_libraries(test_json_locale PRIVATE hantek_core)
add_test(NAME TestJsonLocale COMMAND test_json_locale)
set_tests_properties(TestJsonLocale PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 10)

add_executable(test_rpc_contracts tests/test_rpc_contracts.cpp)
target_link_libraries(test_rpc_contracts PRIVATE hantek_core)
add_test(NAME TestRpcContracts COMMAND test_rpc_contracts)

add_executable(test_pattern_editor tests/test_pattern_editor.cpp)
target_link_libraries(test_pattern_editor PRIVATE hantek_core)
add_test(NAME TestPatternEditor COMMAND test_pattern_editor)

add_executable(test_presets tests/test_automotive_presets.cpp)
target_link_libraries(test_presets PRIVATE hantek_core)
add_test(NAME TestAutomotivePresets COMMAND test_presets WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_dsp_bin tests/test_dsp.cpp)
target_link_libraries(test_dsp_bin PRIVATE hantek_core)
add_test(NAME TestDSP COMMAND test_dsp_bin WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_behavior_corpus tests/test_behavior_corpus.cpp)
target_link_libraries(test_behavior_corpus PRIVATE hantek_core)
add_test(NAME TestBehaviorCorpus COMMAND test_behavior_corpus WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_legacy_formats tests/test_legacy_formats.cpp)
target_link_libraries(test_legacy_formats PRIVATE hantek_core)
add_test(NAME TestLegacyFormats COMMAND test_legacy_formats WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_calibration tests/test_calibration.cpp)
target_link_libraries(test_calibration PRIVATE hantek_core)
add_test(NAME TestCalibration COMMAND test_calibration WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_sample_contract tests/test_sample_contract.cpp)
target_link_libraries(test_sample_contract PRIVATE hantek_core)
add_test(NAME TestSampleContract COMMAND test_sample_contract WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_usb tests/test_usb_device.cpp)
target_link_libraries(test_usb PRIVATE hantek_core hantek_usb)
add_test(NAME TestUsbDevice COMMAND test_usb WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_usb_replay tests/test_usb_replay.cpp)
target_link_libraries(test_usb_replay PRIVATE hantek_core hantek_usb)
add_test(NAME TestUsbReplay COMMAND test_usb_replay WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(benchmark_recording EXCLUDE_FROM_ALL tools/benchmark_recording.cpp)
target_link_libraries(benchmark_recording PRIVATE hantek_core hantek_recording)
if(WIN32)
    target_link_libraries(benchmark_recording PRIVATE psapi)
endif()

add_executable(test_capture_rec tests/test_capture_recording.cpp)
target_link_libraries(test_capture_rec PRIVATE hantek_core hantek_recording)
add_test(NAME TestCaptureRecording COMMAND test_capture_rec)

find_package(Python3 QUIET COMPONENTS Interpreter)
# The test injects a native shared library through the process loader.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND Python3_Interpreter_FOUND
   AND NOT ENABLE_SANITIZERS AND NOT CMAKE_CROSSCOMPILING)
    add_library(doctor_usb_mock MODULE tests/doctor_usb_mock.cpp)
    target_link_libraries(doctor_usb_mock PRIVATE libusb)
    add_test(NAME TestDoctorUsbStages COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_doctor_usb_stages.py"
        "$<TARGET_FILE:librescope_doctor>" "$<TARGET_FILE:doctor_usb_mock>")
    set_tests_properties(TestDoctorUsbStages PROPERTIES TIMEOUT 15)
endif()
if(Python3_Interpreter_FOUND)
    add_test(NAME TestAcqdArguments COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_acqd_arguments.py" $<TARGET_FILE:librescope_acqd>)
    add_test(NAME TestRecordingIoFailure COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_recording_io_failure.py"
        $<TARGET_FILE:librescope_acqd> $<TARGET_FILE:librescope_recovery>)
    set_tests_properties(TestRecordingIoFailure PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 20)
    add_test(NAME TestRecordingStall COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_recording_stall.py" $<TARGET_FILE:librescope_acqd>)
    set_tests_properties(TestRecordingStall PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 25)
    add_test(NAME TestRecordingStallResume COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_recording_stall.py" $<TARGET_FILE:librescope_acqd> --resume)
    set_tests_properties(TestRecordingStallResume PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 95)
    add_test(NAME TestRecoveryInterruption COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_recovery_interruption.py"
        $<TARGET_FILE:librescope_recovery> $<TARGET_FILE:librescope_acqd> $<TARGET_FILE:librescope_export>)
    set_tests_properties(TestRecoveryInterruption PROPERTIES TIMEOUT 40)
    # The fault is injected with LD_PRELOAD, which a statically linked executable ignores.
    string(REGEX MATCH "(^| )-static( |$)" librescope_static_link "${CMAKE_EXE_LINKER_FLAGS} ${CMAKE_EXE_LINKER_FLAGS_INIT}")
    if (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ENABLE_SANITIZERS AND NOT librescope_static_link)
        add_library(recovery_sync_fault MODULE tests/recovery_sync_fault.cpp)
        target_link_libraries(recovery_sync_fault PRIVATE ${CMAKE_DL_LIBS})
        add_test(NAME TestRecoverySyncFailure COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_recovery_sync_failure.py"
            $<TARGET_FILE:librescope_recovery> $<TARGET_FILE:recovery_sync_fault>)
        set_tests_properties(TestRecoverySyncFailure PROPERTIES TIMEOUT 15)
    endif()
    if (ENABLE_SANITIZERS)
        set_tests_properties(TestRecoveryInterruption PROPERTIES TIMEOUT 400
            ENVIRONMENT "LIBRESCOPE_RECOVERY_TEST_TIMEOUT=120")
    endif()
endif()

if (TARGET test_gui_smoke)
    add_test(NAME TestGuiSmoke COMMAND test_gui_smoke WORKING_DIRECTORY "${replay_test_dir}")
endif()

if (TARGET test_quick_smoke)
    add_test(NAME TestQuickSmoke COMMAND test_quick_smoke WORKING_DIRECTORY "${replay_test_dir}")
    set(software_test_dir "${CMAKE_CURRENT_BINARY_DIR}/software-render-tests")
    foreach(sample AM_ACTUATORS_CCSV AM_IGNITION_S_SDPL)
        configure_file(tests/fixtures/triangle.amr
            "${software_test_dir}/Hantek1008C/Auto/wfm/${sample}.amr" COPYONLY)
    endforeach()
    add_test(NAME TestQuickSoftwareSmoke COMMAND test_quick_smoke WORKING_DIRECTORY "${software_test_dir}")
    # Same executable and steps as TestQuickSmoke, so the same limit. A quiet run
    # takes 12.8 s on x86-64 and ~20 s on a Raspberry Pi 4, where 25 s timed out
    # under ctest --parallel 4.
    set_tests_properties(TestQuickSoftwareSmoke PROPERTIES TIMEOUT 60
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
endif()

if (TARGET benchmark_renderer)
    add_test(NAME TestBenchmarkRenderer COMMAND benchmark_renderer WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

add_test(NAME TestBenchmarkPipeline COMMAND benchmark_pipeline)
add_test(NAME TestBenchmarkPipelineRaw16
    COMMAND benchmark_pipeline --channels 8 --raw16 --no-replay-cache --sync-on-close)
set_tests_properties(TestBenchmarkPipeline TestBenchmarkPipelineRaw16 PROPERTIES TIMEOUT 30)
# The benchmarks assert correctness only; their timings are informative and
# contended under `ctest -j`. For reference numbers run them alone:
#   ctest -L benchmark --parallel 1
set_tests_properties(TestBenchmarkPipeline TestBenchmarkPipelineRaw16 PROPERTIES LABELS benchmark)
if (TARGET benchmark_renderer)
    set_tests_properties(TestBenchmarkRenderer PROPERTIES LABELS benchmark)
endif()
if (ENABLE_SANITIZERS)
    # Full Debug ASan/UBSan pipeline requires extended timeout under instrumentation.
    set_tests_properties(TestBenchmarkPipeline TestBenchmarkPipelineRaw16 PROPERTIES TIMEOUT 600)
endif()

add_executable(test_portable_diagnostics tests/test_portable_diagnostics.cpp)
target_link_libraries(test_portable_diagnostics PRIVATE hantek_core hantek_usb)
add_test(NAME TestPortableDiagnostics COMMAND test_portable_diagnostics WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(TestPortableDiagnostics PROPERTIES TIMEOUT 15)

# GoogleTest suite if available
if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/googletest/googletest")
    add_executable(test_gtest_all
        tests/gtest_main.cpp
        vendor/googletest/googletest/src/gtest-all.cc
    )
    target_include_directories(test_gtest_all PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_include_directories(test_gtest_all SYSTEM PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/vendor/googletest/googletest/include
        ${CMAKE_CURRENT_SOURCE_DIR}/vendor/googletest/googletest
    )
    target_link_libraries(test_gtest_all PRIVATE hantek_core hantek_usb hantek_recording)
    add_test(NAME GoogleTestSuite COMMAND test_gtest_all WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

# Global Test Properties: define timeout de 15 segundos para todos os testes
set_tests_properties(
    TestAmrParser
    TestSimulatedDevice
    TestProtocol
    TestAutomotivePresets
    TestDSP
    TestUsbDevice
    TestUsbReplay
    TestCaptureRecording
    PROPERTIES TIMEOUT 15
)
if (TARGET test_gui_smoke)
    set_tests_properties(TestGuiSmoke PROPERTIES TIMEOUT 15)
endif()
if (TARGET test_quick_smoke)
    set_tests_properties(TestQuickSmoke PROPERTIES TIMEOUT 60)
endif()
if (TARGET benchmark_renderer)
    set_tests_properties(TestBenchmarkRenderer PROPERTIES TIMEOUT 15)
endif()
if (TARGET test_gtest_all)
    set_tests_properties(GoogleTestSuite PROPERTIES TIMEOUT 15)
endif()

if(TARGET test_quick_smoke AND TARGET Qt6::Network)
    add_executable(test_local_service tests/test_local_service.cpp)
    target_link_libraries(test_local_service PRIVATE hantek_presentation)
    add_dependencies(test_local_service librescope_acqd)
    add_test(NAME TestLocalService COMMAND test_local_service $<TARGET_FILE:librescope_acqd>)
    set_tests_properties(TestLocalService PROPERTIES TIMEOUT 30)

    add_executable(test_service_peer_churn tests/test_service_peer_churn.cpp)
    target_link_libraries(test_service_peer_churn PRIVATE hantek_presentation)
    add_dependencies(test_service_peer_churn librescope_acqd)
    add_test(NAME TestServicePeerChurn COMMAND test_service_peer_churn $<TARGET_FILE:librescope_acqd>)
    set_tests_properties(TestServicePeerChurn PROPERTIES TIMEOUT 60)
endif()

add_executable(test_preview_envelope tests/test_preview_envelope.cpp)
target_link_libraries(test_preview_envelope PRIVATE hantek_core hantek_recording)
add_test(NAME TestPreviewEnvelope COMMAND test_preview_envelope WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(TestPreviewEnvelope PROPERTIES TIMEOUT 15)

add_executable(test_block_pool tests/test_block_pool.cpp)
target_link_libraries(test_block_pool PRIVATE hantek_core hantek_recording librescope_local_server)
target_compile_options(test_block_pool PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
add_test(NAME TestBlockPool COMMAND test_block_pool WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(TestBlockPool PROPERTIES TIMEOUT 15)

add_executable(test_acquisition_state_machine tests/test_acquisition_state_machine.cpp)
target_link_libraries(test_acquisition_state_machine PRIVATE hantek_core hantek_recording hantek_usb librescope_local_server)
# The USB recovery scenarios run for fixed wall-clock durations; they are
# separate tests so they overlap with the rest under `ctest -j`.
set(acquisition_roll_recovery
    "Roll resumes recording after a USB read timeout"
    "Roll resumes recording after a missing USB device returns"
    "Roll resumes after the device disappears during payload read"
    "Roll records one gap across an interrupted rearm"
    "Stopping during USB reopen preserves a terminal gap"
    "Roll records a terminal gap if USB does not reopen")
set(acquisition_scan_recovery "Scan resumes after the device disappears during payload read")
list(TRANSFORM acquisition_roll_recovery PREPEND "-" OUTPUT_VARIABLE acquisition_core_excluded)
list(APPEND acquisition_core_excluded "-${acquisition_scan_recovery}")
add_test(NAME TestAcquisitionStateMachine
    COMMAND test_acquisition_state_machine ${acquisition_core_excluded}
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME TestAcquisitionRollRecovery
    COMMAND test_acquisition_state_machine ${acquisition_roll_recovery}
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME TestAcquisitionScanRecovery
    COMMAND test_acquisition_state_machine ${acquisition_scan_recovery}
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(TestAcquisitionStateMachine TestAcquisitionRollRecovery TestAcquisitionScanRecovery
    PROPERTIES TIMEOUT 30)

add_executable(test_probe_and_calibration_profiles tests/test_probe_and_calibration_profiles.cpp)
target_link_libraries(test_probe_and_calibration_profiles PRIVATE hantek_core hantek_recording)
add_test(NAME TestProbeAndCalibrationProfiles COMMAND test_probe_and_calibration_profiles WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(TestProbeAndCalibrationProfiles PROPERTIES TIMEOUT 15)

add_executable(test_lsrec_integrity tests/test_lsrec_integrity.cpp)
target_link_libraries(test_lsrec_integrity PRIVATE hantek_core hantek_recording)
# The byte-boundary cases rewrite and reopen a file for every truncation point
# and bit flip; each runs as its own test so they proceed in parallel.
set(lsrec_exhaustive_cases test_v3_integrity_across_byte_boundaries
    test_v4_integrity_across_byte_boundaries test_v5_integrity_across_byte_boundaries)
list(TRANSFORM lsrec_exhaustive_cases PREPEND "-" OUTPUT_VARIABLE lsrec_exhaustive_excluded)
add_test(NAME TestLsrecIntegrity COMMAND test_lsrec_integrity ${lsrec_exhaustive_excluded})
set_tests_properties(TestLsrecIntegrity PROPERTIES TIMEOUT 30)
foreach(lsrec_case IN LISTS lsrec_exhaustive_cases)
    string(REGEX REPLACE "^test_(v[0-9])_.*" "\\1" lsrec_version "${lsrec_case}")
    add_test(NAME TestLsrecIntegrityBoundaries_${lsrec_version} COMMAND test_lsrec_integrity ${lsrec_case})
    set_tests_properties(TestLsrecIntegrityBoundaries_${lsrec_version} PROPERTIES TIMEOUT 30)
endforeach()

add_executable(test_recording_queue_control tests/test_recording_queue_control.cpp)
target_link_libraries(test_recording_queue_control PRIVATE hantek_core hantek_recording)
add_test(NAME TestRecordingQueueControl COMMAND test_recording_queue_control)
set_tests_properties(TestRecordingQueueControl PROPERTIES TIMEOUT 15)

add_executable(test_capture_rotation tests/test_capture_rotation.cpp)
target_link_libraries(test_capture_rotation PRIVATE hantek_core hantek_recording)
add_test(NAME TestCaptureRotation COMMAND test_capture_rotation)
set_tests_properties(TestCaptureRotation PROPERTIES TIMEOUT 15)
if(Python3_Interpreter_FOUND)
    add_test(NAME TestSoakManifestAudit COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_soak_manifest_audit.py"
        "$<TARGET_FILE:test_capture_rotation>" "$<TARGET_FILE:librescope_acqd>"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/audit_soak_manifest.py"
        "$<TARGET_FILE:librescope_export>" "$<TARGET_FILE:librescope_recovery>")
    set_tests_properties(TestSoakManifestAudit PROPERTIES TIMEOUT 15)
    add_test(NAME TestManualSoakWorkflow COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_manual_soak_workflow.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_manual_soak.py" "$<TARGET_FILE:librescope_acqd>")
    set_tests_properties(TestManualSoakWorkflow PROPERTIES TIMEOUT 30)
endif()

add_executable(test_capture_durability_and_faults tests/test_capture_durability_and_faults.cpp)
target_link_libraries(test_capture_durability_and_faults PRIVATE hantek_core hantek_recording)
add_test(NAME TestCaptureDurabilityAndFaults COMMAND test_capture_durability_and_faults)
set_tests_properties(TestCaptureDurabilityAndFaults PROPERTIES TIMEOUT 15)

add_executable(test_indexed_capture_replay tests/test_indexed_capture_replay.cpp)
target_link_libraries(test_indexed_capture_replay PRIVATE hantek_core hantek_recording)
add_test(NAME TestIndexedCaptureReplay COMMAND test_indexed_capture_replay)
set_tests_properties(TestIndexedCaptureReplay PROPERTIES TIMEOUT 15)

add_executable(test_streaming_export tests/test_streaming_export.cpp)
target_link_libraries(test_streaming_export PRIVATE hantek_core hantek_recording)
add_test(NAME TestStreamingExport COMMAND test_streaming_export)
set_tests_properties(TestStreamingExport PROPERTIES TIMEOUT 15)

if (TARGET hantek_presentation AND TARGET Qt6::Gui)
    add_executable(test_measurement_corrections tests/test_measurement_corrections.cpp)
    target_link_libraries(test_measurement_corrections PRIVATE hantek_presentation)
    add_test(NAME TestMeasurementCorrections COMMAND test_measurement_corrections WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestMeasurementCorrections PROPERTIES TIMEOUT 15)

    add_executable(test_twenty_measurements tests/test_twenty_measurements.cpp)
    target_link_libraries(test_twenty_measurements PRIVATE hantek_presentation)
    add_test(NAME TestTwentyMeasurements COMMAND test_twenty_measurements WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestTwentyMeasurements PROPERTIES TIMEOUT 15)

    add_executable(test_fft_integration tests/test_fft_integration.cpp)
    target_link_libraries(test_fft_integration PRIVATE hantek_presentation)
    add_test(NAME TestFftIntegration COMMAND test_fft_integration WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestFftIntegration PROPERTIES TIMEOUT 15)

    add_executable(test_local_history tests/test_local_history.cpp)
    target_link_libraries(test_local_history PRIVATE hantek_presentation)
    add_test(NAME TestLocalHistory COMMAND test_local_history WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestLocalHistory PROPERTIES TIMEOUT 15)

    add_executable(test_math_channels tests/test_math_channels.cpp)
    target_link_libraries(test_math_channels PRIVATE hantek_presentation)
    add_test(NAME TestMathChannels COMMAND test_math_channels WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestMathChannels PROPERTIES TIMEOUT 15)

    add_executable(test_xy_plot tests/test_xy_plot.cpp)
    target_link_libraries(test_xy_plot PRIVATE hantek_presentation)
    add_test(NAME TestXyPlot COMMAND test_xy_plot WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestXyPlot PROPERTIES TIMEOUT 15)

    add_executable(test_cursor_system tests/test_cursor_system.cpp)
    target_link_libraries(test_cursor_system PRIVATE hantek_presentation)
    add_test(NAME TestCursorSystem COMMAND test_cursor_system WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestCursorSystem PROPERTIES TIMEOUT 15)

    add_executable(test_reference_trace tests/test_reference_trace.cpp)
    target_compile_options(test_reference_trace PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
    target_link_libraries(test_reference_trace PRIVATE hantek_presentation)
    add_test(NAME TestReferenceTrace COMMAND test_reference_trace WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestReferenceTrace PROPERTIES TIMEOUT 15)

    add_executable(test_preset_application tests/test_preset_application.cpp)
    target_compile_options(test_preset_application PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
    target_link_libraries(test_preset_application PRIVATE hantek_presentation)
    add_test(NAME TestPresetApplication COMMAND test_preset_application WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestPresetApplication PROPERTIES TIMEOUT 15)

    add_executable(test_automotive_catalog tests/test_automotive_catalog.cpp)
    target_compile_options(test_automotive_catalog PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
    target_link_libraries(test_automotive_catalog PRIVATE hantek_presentation)
    add_test(NAME TestAutomotiveCatalog COMMAND test_automotive_catalog WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestAutomotiveCatalog PROPERTIES TIMEOUT 15)

    add_executable(test_automotive_analyzer tests/test_automotive_analyzer.cpp)
    target_compile_options(test_automotive_analyzer PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
    target_link_libraries(test_automotive_analyzer PRIVATE hantek_presentation)
    add_test(NAME TestAutomotiveAnalyzer COMMAND test_automotive_analyzer WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestAutomotiveAnalyzer PROPERTIES TIMEOUT 15)

    add_executable(test_digital_pattern tests/test_digital_pattern.cpp)
    target_compile_options(test_digital_pattern PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
    target_link_libraries(test_digital_pattern PRIVATE hantek_presentation)
    add_test(NAME TestDigitalPattern COMMAND test_digital_pattern
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/reverse-engineering/evidence/generator/patterns")
    set_tests_properties(TestDigitalPattern PROPERTIES TIMEOUT 15)

    add_executable(test_generator_backend tests/test_generator_backend.cpp)
    target_link_libraries(test_generator_backend PRIVATE hantek_presentation)
    add_test(NAME TestGeneratorBackend COMMAND test_generator_backend "$<TARGET_FILE:librescope_acqd>" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestGeneratorBackend PROPERTIES TIMEOUT 25)

    add_executable(test_session_document tests/test_session_document.cpp)
    target_compile_options(test_session_document PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
    target_link_libraries(test_session_document PRIVATE hantek_presentation)
    add_test(NAME TestSessionDocument COMMAND test_session_document WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestSessionDocument PROPERTIES TIMEOUT 15)

    add_executable(test_report_generator tests/test_report_generator.cpp)
    target_compile_options(test_report_generator PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
    target_link_libraries(test_report_generator PRIVATE hantek_presentation)
    add_test(NAME TestReportGenerator COMMAND test_report_generator WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(TestReportGenerator PROPERTIES TIMEOUT 20)
endif()

if(Python3_Interpreter_FOUND)
    set(shutdown_observer)
    if (TARGET test_quick_smoke)
        set(shutdown_observer --observer $<TARGET_FILE:test_quick_smoke>)
    endif()
    add_test(NAME TestServiceShutdown COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_service_shutdown.py" $<TARGET_FILE:librescope_acqd> ${shutdown_observer})
    set_tests_properties(TestServiceShutdown PROPERTIES TIMEOUT 45)
    # Two simulated daemons with private sandboxes and endpoints run side by side.
    add_test(NAME TestMultiInstance COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_multi_instance.py" $<TARGET_FILE:librescope_acqd>)
    set_tests_properties(TestMultiInstance PROPERTIES TIMEOUT 60)
endif()

# ==============================================================================
# Instalação e Empacotamento CPack (G39)
# ==============================================================================
include(GNUInstallDirs)

if ((WIN32 AND usb_runtime_files) OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if (WIN32)
        set(installed_smoke_test TestWindowsInstalledHeadless)
    else()
        set(installed_smoke_test TestLinuxInstalledHeadless)
    endif()
    add_test(NAME ${installed_smoke_test}
        COMMAND ${CMAKE_COMMAND} -DBUILD_DIR=${CMAKE_BINARY_DIR} -DCONFIG=$<CONFIG>
            -DBINDIR=${CMAKE_INSTALL_BINDIR}
            -DDATADIR=${CMAKE_INSTALL_DATADIR}
            -DEXE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}
            "-DPYTHON_EXECUTABLE=${Python3_EXECUTABLE}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_installed_headless.cmake)
    set_tests_properties(${installed_smoke_test} PROPERTIES TIMEOUT 180)
endif()
set(librescope_license_dir "${CMAKE_INSTALL_DATADIR}/librescope/licenses")
install(FILES LICENSE DESTINATION "${librescope_license_dir}")
install(FILES vendor/json11/LICENSE.txt DESTINATION "${librescope_license_dir}" RENAME json11-LICENSE.txt)
install(FILES tools/run_manual_soak.py tools/audit_soak_manifest.py docs/goal/manual-usb-soak.md
    DESTINATION "${CMAKE_INSTALL_DATADIR}/librescope/soak")
if (WIN32 AND usb_runtime_files)
    install(FILES ${usb_runtime_files} DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES vendor/libusb/COPYING DESTINATION "${librescope_license_dir}" RENAME libusb-COPYING.txt)
endif()
if (MINGW AND usb_runtime_files)
    get_filename_component(mingw_root "${compiler_bin}" DIRECTORY)
    foreach(component gcc winpthreads)
        if (IS_DIRECTORY "${mingw_root}/licenses/${component}")
            install(DIRECTORY "${mingw_root}/licenses/${component}" DESTINATION "${librescope_license_dir}/mingw")
        endif()
    endforeach()
endif()

# Instalação dos executáveis
install(TARGETS
    hantek_cli
    librescope_acqd
    librescope_recovery
    librescope_export
    librescope_doctor
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if (TARGET hantek_quick)
    install(TARGETS hantek_quick RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    if (WIN32)
        install(DIRECTORY vendor/qt/ DESTINATION "${librescope_license_dir}/qt")
        get_target_property(qt_qmake Qt${QT_VERSION_MAJOR}::qmake IMPORTED_LOCATION)
        get_filename_component(qt_bin "${qt_qmake}" DIRECTORY)
        find_program(LIBRESCOPE_WINDEPLOYQT windeployqt HINTS "${qt_bin}" NO_DEFAULT_PATH REQUIRED)
        string(CONFIGURE [=[
            execute_process(
                COMMAND "@LIBRESCOPE_WINDEPLOYQT@" --qmldir "@CMAKE_CURRENT_SOURCE_DIR@/qml"
                    "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/@CMAKE_INSTALL_BINDIR@/hantek_quick.exe"
                COMMAND_ERROR_IS_FATAL ANY
            )
        ]=] qt_install_deployment @ONLY)
        install(CODE "${qt_install_deployment}")
    endif()
endif()

if (TARGET librescope_driver)
    install(TARGETS librescope_driver RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES installer/windows/install_driver_win.ps1 installer/windows/hantek1008c_winusb.inf
        DESTINATION ${CMAKE_INSTALL_DATADIR}/librescope/windows)
endif()

# Instalação de regras udev e scripts no Linux
if (UNIX AND NOT APPLE)
    install(FILES udev/99-hantek1008c.rules DESTINATION ${CMAKE_INSTALL_DATADIR}/librescope/udev)
    install(PROGRAMS udev/install_udev.sh DESTINATION ${CMAKE_INSTALL_DATADIR}/librescope/udev)
    # systemd units are installed but never enabled; starting them is the operator's choice.
    # Render them at install time: CPack installs under /usr whatever prefix was configured.
    install(CODE "
        set(LIBRESCOPE_BINDIR \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}\")
        foreach(unit librescope-record@.service librescope-serve.service)
            configure_file(\"${CMAKE_CURRENT_SOURCE_DIR}/installer/linux/systemd/\${unit}.in\"
                \"${CMAKE_BINARY_DIR}/systemd/\${unit}\" @ONLY)
        endforeach()
        file(INSTALL DESTINATION \"\${CMAKE_INSTALL_PREFIX}/lib/systemd/system\" TYPE FILE
            FILES \"${CMAKE_BINARY_DIR}/systemd/librescope-record@.service\")
        file(INSTALL DESTINATION \"\${CMAKE_INSTALL_PREFIX}/lib/systemd/user\" TYPE FILE
            FILES \"${CMAKE_BINARY_DIR}/systemd/librescope-serve.service\")
    ")
    install(FILES installer/linux/systemd/record.conf.example DESTINATION ${CMAKE_INSTALL_DATADIR}/librescope/systemd)
endif()

# Configuração CPack
set(CPACK_PACKAGE_NAME "LibreScope1008C")
set(CPACK_PACKAGE_VENDOR "LibreScope Project")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Osciloscopio Automotivo Hantek 1008C Nativo em C++23 e Qt Quick")
set(CPACK_PACKAGE_VERSION_MAJOR "1")
set(CPACK_PACKAGE_VERSION_MINOR "0")
set(CPACK_PACKAGE_VERSION_PATCH "0")
if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
endif()
if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
    set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
endif()

if (WIN32)
    set(CPACK_GENERATOR "ZIP")
else()
    set(CPACK_GENERATOR "TGZ;DEB")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Fabio Rossini Sluzala <fabio3rs@gmail.com>")
    set(CPACK_DEBIAN_PACKAGE_SECTION "electronics")
    if(NOT CMAKE_CROSSCOMPILING AND NOT DEFINED CPACK_DEBIAN_PACKAGE_SHLIBDEPS)
        find_program(LIBRESCOPE_DPKG_SHLIBDEPS dpkg-shlibdeps)
        if(LIBRESCOPE_DPKG_SHLIBDEPS)
            set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
        endif()
    endif()
    if(NOT DEFINED CPACK_DEBIAN_PACKAGE_DEPENDS)
        # CPack can run with a different PATH from CMake. Keep baseline
        # dependencies even when CPack cannot run dpkg-shlibdeps.
        set(CPACK_DEBIAN_PACKAGE_DEPENDS "libusb-1.0-0, libc6, libstdc++6")
    endif()
    if(TARGET hantek_quick AND QT_VERSION_MAJOR EQUAL 6)
        set(librescope_qml_deps
            qt6-qpa-plugins
            qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-templates
            qml6-module-qtquick-layouts qml6-module-qtquick-window qml6-module-qtqml-workerscript
            qml6-module-qtquick-dialogs qml6-module-qt-labs-folderlistmodel
            # Toolbar and dialog icons are Unicode symbols and emoji that the
            # default Raspberry Pi OS fonts lack (they render as empty boxes).
            fonts-symbola)
        if(CPACK_DEBIAN_PACKAGE_DEPENDS)
            list(PREPEND librescope_qml_deps "${CPACK_DEBIAN_PACKAGE_DEPENDS}")
        endif()
        list(JOIN librescope_qml_deps ", " CPACK_DEBIAN_PACKAGE_DEPENDS)
        set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-wayland")
    endif()
    if(CMAKE_CROSSCOMPILING AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
       CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
        set(CPACK_SYSTEM_NAME "Linux-arm64")
        if(NOT DEFINED CPACK_DEBIAN_PACKAGE_ARCHITECTURE)
            set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
        endif()
    endif()
endif()

# User-mode emulation (QEMU) runs every test several times slower than native;
# scale each limit instead of tuning tests one by one.
if (CMAKE_CROSSCOMPILING_EMULATOR)
    get_property(librescope_tests DIRECTORY PROPERTY TESTS)
    foreach(test IN LISTS librescope_tests)
        get_test_property(${test} TIMEOUT limit)
        if (NOT limit)
            set(limit 60)
        endif()
        math(EXPR limit "${limit} * 20")
        set_tests_properties(${test} PROPERTIES TIMEOUT ${limit})
    endforeach()
endif()

include(CPack)
