include(dependencies/GoogleTest)
include(GoogleTest)

# Exercise replay and preset loading in a build-local copy of the expected layout.
# Each file contains the same synthetic 16-sample triangle wave.
set(replay_test_dir "${CMAKE_BINARY_DIR}/replay-tests")
foreach(sample AM_ACTUATORS_CCSV AM_IGNITION_S_SDPL)
    configure_file(fixtures/triangle.amr
        "${replay_test_dir}/Hantek1008C/Auto/wfm/${sample}.amr" COPYONLY)
endforeach()

add_executable(librescope_tests
    core/amr_parser_test.cpp
    core/legacy_formats_test.cpp
    core/sample_contract_test.cpp
    core/json_locale_test.cpp
    core/pattern_editor_test.cpp
    core/probe_and_calibration_profiles_test.cpp
    protocol/protocol_test.cpp
    protocol/calibration_test.cpp
    usb/simulated_device_test.cpp
    usb/usb_device_test.cpp
    usb/usb_replay_test.cpp
    usb/portable_diagnostics_test.cpp
    dsp/dsp_test.cpp
    dsp/behavior_corpus_test.cpp
    automotive/automotive_presets_test.cpp
    rpc/rpc_wire_test.cpp
    rpc/rpc_contracts_test.cpp
    recording/capture_recording_test.cpp
    recording/preview_envelope_test.cpp
    recording/recording_queue_control_test.cpp
    recording/capture_rotation_test.cpp
    recording/capture_durability_and_faults_test.cpp
    recording/lsrec_integrity_test.cpp
    recording/indexed_capture_replay_test.cpp
    recording/streaming_export_test.cpp
    acquisition/block_pool_test.cpp
    acquisition/acquisition_state_machine_test.cpp
    integration/acqd_arguments_test.cpp
    integration/doctor_usb_stages_test.cpp
    integration/multi_instance_test.cpp
    integration/recording_io_failure_test.cpp
    integration/recording_stall_test.cpp
    integration/recovery_interruption_test.cpp
    integration/recovery_sync_failure_test.cpp
    integration/service_shutdown_test.cpp
    support/process_runner.cpp
    support/rpc_client.cpp
)
target_include_directories(librescope_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(librescope_tests PRIVATE
    LIBRESCOPE_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    LIBRESCOPE_REPLAY_TEST_DIR="${replay_test_dir}"
    LIBRESCOPE_TEST_ACQD_PATH="$<TARGET_FILE:librescope_acqd>"
    LIBRESCOPE_TEST_RECOVERY_PATH="$<TARGET_FILE:librescope_recovery>"
    LIBRESCOPE_TEST_EXPORT_PATH="$<TARGET_FILE:librescope_export>"
    LIBRESCOPE_TEST_DOCTOR_PATH="$<TARGET_FILE:librescope_doctor>"
)
target_link_libraries(librescope_tests PRIVATE
    librescope_headless
    GTest::gtest_main
)
add_dependencies(librescope_tests
    librescope_acqd
    librescope_recovery
    librescope_export
    librescope_doctor
)

set(librescope_timeout_scale 1)
if(CMAKE_CROSSCOMPILING_EMULATOR)
    set(librescope_timeout_scale 20)
    target_compile_definitions(librescope_tests PRIVATE
        LIBRESCOPE_TEST_EMULATOR="${CMAKE_CROSSCOMPILING_EMULATOR}"
    )
endif()

math(EXPR librescope_core_timeout "30 * ${librescope_timeout_scale}")
set(librescope_core_test_props TIMEOUT ${librescope_core_timeout})
if(ENABLE_SANITIZERS)
    math(EXPR librescope_core_asan_timeout "180 * ${librescope_timeout_scale}")
    set(librescope_core_test_props TIMEOUT ${librescope_core_asan_timeout} ENVIRONMENT "LIBRESCOPE_RECOVERY_TEST_TIMEOUT=120")
endif()

gtest_discover_tests(librescope_tests
    DISCOVERY_MODE PRE_TEST
    TEST_PREFIX "core."
    PROPERTIES ${librescope_core_test_props}
)

if(TARGET librescope_driver)
    add_test(NAME TestWindowsDriverSelectionGuards
        COMMAND ${CMAKE_COMMAND} -DDRIVER=$<TARGET_FILE:librescope_driver>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_windows_driver_selection.cmake)
    set_tests_properties(TestWindowsDriverSelectionGuards PROPERTIES TIMEOUT 10)
endif()

add_test(NAME TestDoctorPassive
    COMMAND ${CMAKE_COMMAND} -DDOCTOR=$<TARGET_FILE:librescope_doctor>
        -DCLI=$<TARGET_FILE:hantek_cli>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_doctor_passive.cmake)
set_tests_properties(TestDoctorPassive PROPERTIES TIMEOUT 10)

# The tests below inject native shared libraries through the Linux process loader.
string(REGEX MATCH "(^| )-static( |$)" librescope_static_link "${CMAKE_EXE_LINKER_FLAGS} ${CMAKE_EXE_LINKER_FLAGS_INIT}")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ENABLE_SANITIZERS AND NOT CMAKE_CROSSCOMPILING)
    add_library(doctor_usb_mock MODULE doctor_usb_mock.cpp)
    target_link_libraries(doctor_usb_mock PRIVATE libusb)
    target_compile_definitions(librescope_tests PRIVATE
        LIBRESCOPE_TEST_DOCTOR_MOCK_PATH="$<TARGET_FILE:doctor_usb_mock>"
    )
    add_dependencies(librescope_tests doctor_usb_mock)

    if(NOT librescope_static_link)
        add_library(recovery_sync_fault MODULE recovery_sync_fault.cpp)
        target_link_libraries(recovery_sync_fault PRIVATE ${CMAKE_DL_LIBS})
        target_compile_definitions(librescope_tests PRIVATE
            LIBRESCOPE_TEST_RECOVERY_FAULT_PATH="$<TARGET_FILE:recovery_sync_fault>"
        )
        add_dependencies(librescope_tests recovery_sync_fault)
    endif()
endif()

if(LIBRESCOPE_TEST_PYTHON_TOOLS)
    find_package(Python3 QUIET COMPONENTS Interpreter)
endif()
if(LIBRESCOPE_TEST_PYTHON_TOOLS AND Python3_Interpreter_FOUND)
    add_executable(generate_rotated_capture tooling/generate_rotated_capture.cpp)
    target_link_libraries(generate_rotated_capture PRIVATE hantek_core hantek_recording)
    add_test(NAME TestSoakManifestAudit COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/test_soak_manifest_audit.py"
        "$<TARGET_FILE:generate_rotated_capture>" "$<TARGET_FILE:librescope_acqd>"
        "${PROJECT_SOURCE_DIR}/tools/audit_soak_manifest.py"
        "$<TARGET_FILE:librescope_export>" "$<TARGET_FILE:librescope_recovery>")
    set_tests_properties(TestSoakManifestAudit PROPERTIES TIMEOUT 15)
    add_test(NAME TestManualSoakWorkflow COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/test_manual_soak_workflow.py"
        "${PROJECT_SOURCE_DIR}/tools/run_manual_soak.py" "$<TARGET_FILE:librescope_acqd>")
    set_tests_properties(TestManualSoakWorkflow PROPERTIES TIMEOUT 30)
endif()

if(TARGET hantek_widgets)
    add_executable(librescope_widgets_tests widgets/widgets_smoke_test.cpp)
    target_include_directories(librescope_widgets_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(librescope_widgets_tests PRIVATE
        LIBRESCOPE_REPLAY_TEST_DIR="${replay_test_dir}"
    )
    target_link_libraries(librescope_widgets_tests PRIVATE hantek_widgets GTest::gtest_main)
    math(EXPR librescope_widgets_timeout "15 * ${librescope_timeout_scale}")
    gtest_discover_tests(librescope_widgets_tests
        DISCOVERY_MODE PRE_TEST
        TEST_PREFIX "widgets."
        PROPERTIES TIMEOUT ${librescope_widgets_timeout} WORKING_DIRECTORY "${replay_test_dir}"
    )
endif()

if(TARGET hantek_quick_frontend)
    add_executable(librescope_quick_tests
        quick/quick_smoke_test.cpp
        quick/quick_service_integration_test.cpp
        support/process_runner.cpp
        support/rpc_client.cpp
    )
    target_include_directories(librescope_quick_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(librescope_quick_tests PRIVATE
        LIBRESCOPE_TEST_ACQD_PATH="$<TARGET_FILE:librescope_acqd>"
        LIBRESCOPE_TEST_RECOVERY_PATH="$<TARGET_FILE:librescope_recovery>"
        LIBRESCOPE_TEST_QUICK_TESTS_PATH="$<TARGET_FILE:librescope_quick_tests>"
    )
    if(CMAKE_CROSSCOMPILING_EMULATOR)
        target_compile_definitions(librescope_quick_tests PRIVATE
            LIBRESCOPE_TEST_EMULATOR="${CMAKE_CROSSCOMPILING_EMULATOR}"
        )
    endif()
    target_link_libraries(librescope_quick_tests PRIVATE hantek_quick_frontend GTest::gtest)
    if(TARGET Qt${QT_VERSION_MAJOR}::Test)
        target_link_libraries(librescope_quick_tests PRIVATE Qt${QT_VERSION_MAJOR}::Test)
    endif()
    add_dependencies(librescope_quick_tests librescope_acqd librescope_recovery)
    math(EXPR librescope_quick_timeout "60 * ${librescope_timeout_scale}")
    gtest_discover_tests(librescope_quick_tests
        DISCOVERY_MODE PRE_TEST
        TEST_PREFIX "quick."
        PROPERTIES TIMEOUT ${librescope_quick_timeout} WORKING_DIRECTORY "${replay_test_dir}"
    )

    set(software_test_dir "${CMAKE_BINARY_DIR}/software-render-tests")
    foreach(sample AM_ACTUATORS_CCSV AM_IGNITION_S_SDPL)
        configure_file(fixtures/triangle.amr
            "${software_test_dir}/Hantek1008C/Auto/wfm/${sample}.amr" COPYONLY)
    endforeach()
    add_test(NAME TestQuickSoftwareSmoke COMMAND librescope_quick_tests --gtest_filter=QuickSmokeTest.MainWindowAndSceneGraph
        WORKING_DIRECTORY "${software_test_dir}")
    set_tests_properties(TestQuickSoftwareSmoke PROPERTIES TIMEOUT 60
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
endif()

if(TARGET hantek_presentation AND TARGET Qt${QT_VERSION_MAJOR}::Gui)
    set(presentation_test_sources
        presentation/presentation_test_main.cpp
        presentation/measurement_corrections_test.cpp
        presentation/twenty_measurements_test.cpp
        presentation/fft_integration_test.cpp
        presentation/local_history_test.cpp
        presentation/math_channels_test.cpp
        presentation/xy_plot_test.cpp
        presentation/cursor_system_test.cpp
        presentation/reference_trace_test.cpp
        presentation/preset_application_test.cpp
        presentation/automotive_catalog_test.cpp
        presentation/automotive_analyzer_test.cpp
        presentation/digital_pattern_test.cpp
        presentation/generator_backend_test.cpp
        presentation/session_document_test.cpp
        presentation/report_generator_test.cpp
    )
    if(TARGET Qt${QT_VERSION_MAJOR}::Network)
        list(APPEND presentation_test_sources
            presentation/local_service_test.cpp
            presentation/service_peer_churn_test.cpp
        )
    endif()
    add_executable(librescope_presentation_tests ${presentation_test_sources})
    set_target_properties(librescope_presentation_tests PROPERTIES AUTOMOC ON)
    target_include_directories(librescope_presentation_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(librescope_presentation_tests PRIVATE
        LIBRESCOPE_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
        LIBRESCOPE_TEST_ACQD_PATH="$<TARGET_FILE:librescope_acqd>"
    )
    target_compile_options(librescope_presentation_tests PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
    target_link_libraries(librescope_presentation_tests PRIVATE hantek_presentation GTest::gtest)
    add_dependencies(librescope_presentation_tests librescope_acqd)
    math(EXPR librescope_pres_timeout "60 * ${librescope_timeout_scale}")
    gtest_discover_tests(librescope_presentation_tests
        DISCOVERY_MODE PRE_TEST
        TEST_PREFIX "presentation."
        PROPERTIES TIMEOUT ${librescope_pres_timeout} WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    )
endif()

if((WIN32 AND LIBRESCOPE_USB_RUNTIME_FILES) OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(WIN32)
        set(installed_smoke_test TestWindowsInstalledHeadless)
    else()
        set(installed_smoke_test TestLinuxInstalledHeadless)
    endif()
    set(installed_python_arg)
    if(LIBRESCOPE_TEST_PYTHON_TOOLS AND Python3_Interpreter_FOUND)
        set(installed_python_arg "-DPYTHON_EXECUTABLE=${Python3_EXECUTABLE}")
    endif()
    add_test(NAME ${installed_smoke_test}
        COMMAND ${CMAKE_COMMAND} -DBUILD_DIR=${CMAKE_BINARY_DIR} -DCONFIG=$<CONFIG>
            -DBINDIR=${CMAKE_INSTALL_BINDIR}
            -DDATADIR=${CMAKE_INSTALL_DATADIR}
            -DEXE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}
            ${installed_python_arg}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_installed_headless.cmake)
    set_tests_properties(${installed_smoke_test} PROPERTIES TIMEOUT 180)
endif()

if(TARGET librescope_compression_exp AND TARGET GTest::gtest_main)
    add_executable(test_lsrec_compression recording/lsrec_compression_test.cpp)
    target_include_directories(test_lsrec_compression PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_lsrec_compression PRIVATE librescope_compression_exp GTest::gtest_main)
    gtest_discover_tests(test_lsrec_compression
        DISCOVERY_MODE PRE_TEST
        TEST_PREFIX "compression."
        PROPERTIES TIMEOUT 120
    )
elseif(LIBRESCOPE_REQUIRE_COMPRESSION_EXP)
    message(FATAL_ERROR "test_lsrec_compression requested via LIBRESCOPE_REQUIRE_COMPRESSION_EXP=ON, but librescope_compression_exp target was not created (enable -DLIBRESCOPE_BUILD_BENCHMARKS=ON and ensure libzstd/liblz4 are installed)")
endif()

if(LIBRESCOPE_BUILD_FUZZERS AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_executable(fuzz_rpc_frames fuzz/fuzz_rpc_frames.cpp)
    target_link_libraries(fuzz_rpc_frames PRIVATE hantek_core)
    target_compile_options(fuzz_rpc_frames PRIVATE -fsanitize=fuzzer,address,undefined)
    target_link_options(fuzz_rpc_frames PRIVATE -fsanitize=fuzzer,address,undefined)

    if(TARGET librescope_compression_exp)
        set(LIBRESCOPE_FUZZ_SANITIZERS "fuzzer,address,undefined" CACHE STRING "Sanitizers passed to experimental compression fuzzer")
        add_executable(fuzz_lsrec_compression fuzz/fuzz_lsrec_compression.cpp)
        target_link_libraries(fuzz_lsrec_compression PRIVATE librescope_compression_exp)
        target_compile_options(fuzz_lsrec_compression PRIVATE "-fsanitize=${LIBRESCOPE_FUZZ_SANITIZERS}")
        target_link_options(fuzz_lsrec_compression PRIVATE "-fsanitize=${LIBRESCOPE_FUZZ_SANITIZERS}")
    endif()
endif()

# User-mode emulation (QEMU) runs every test several times slower than native;
# scale each limit instead of tuning tests one by one.
if(CMAKE_CROSSCOMPILING_EMULATOR)
    get_property(librescope_tests DIRECTORY PROPERTY TESTS)
    foreach(test IN LISTS librescope_tests)
        get_test_property(${test} TIMEOUT limit)
        if(NOT limit)
            set(limit 60)
        endif()
        math(EXPR limit "${limit} * 20")
        set_tests_properties(${test} PROPERTIES TIMEOUT ${limit})
    endforeach()
endif()
