# Core static library
add_library(hantek_core STATIC
    backends/simulated_device.cpp
    automotive/preset_database.cpp
    automotive/ignition_analyzer.cpp
    automotive/catalog.cpp
    automotive/automotive_analyzer.cpp
    dsp/fft_processor.cpp
    dsp/math_channel.cpp
    dsp/xy_plot.cpp
    dsp/cursor_system.cpp
    dsp/reference_trace.cpp
    generator/digital_pattern_model.cpp
    generator/pattern_editor.cpp
    storage/session_document.cpp
    storage/scope_set.cpp
    storage/scope_drc.cpp
    ${PROJECT_SOURCE_DIR}/vendor/json11/json11.cpp
)
target_include_directories(hantek_core
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
        ${PROJECT_SOURCE_DIR}
)
target_link_libraries(hantek_core PUBLIC Threads::Threads librescope_build_options)

# Recording & Headless Datalogging static library
add_library(hantek_recording STATIC
    recording/capture_writer.cpp
    recording/capture_reader.cpp
    recording/session_telemetry.cpp
    recording/capture_recovery.cpp
    recording/rotating_capture_writer.cpp
    recording/indexed_capture_reader.cpp
    recording/streaming_exporter.cpp
)
target_include_directories(hantek_recording
    PUBLIC ${PROJECT_SOURCE_DIR}/include
    PRIVATE ${PROJECT_SOURCE_DIR}
)
target_link_libraries(hantek_recording PUBLIC hantek_core)

# USB backend library
add_library(hantek_usb STATIC
    backends/usb_device.cpp
)
target_include_directories(hantek_usb
    PUBLIC ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(hantek_usb PUBLIC libusb Threads::Threads librescope_build_options)

# Local acquisition server library
add_library(librescope_local_server STATIC
    service/usb_calibration.cpp
    service/acquisition_options.cpp
    service/acquisition_run.cpp
    service/acquisition_session.cpp
    service/acquisition_session_generator.cpp
    service/acquisition_session_history.cpp
    service/preview_encoder.cpp
    service/rpc_server.cpp
)
target_include_directories(librescope_local_server
    PUBLIC ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(librescope_local_server
    PUBLIC hantek_core hantek_recording hantek_usb
)
if(WIN32)
    target_sources(librescope_local_server PRIVATE service/local_windows.cpp)
    target_link_libraries(librescope_local_server PUBLIC advapi32)
else()
    target_sources(librescope_local_server PRIVATE service/local_unix.cpp)
endif()

# Aggregator target for all headless libraries
add_library(librescope_headless INTERFACE)
target_link_libraries(librescope_headless INTERFACE
    hantek_core
    hantek_recording
    hantek_usb
    librescope_local_server
)

if(LIBRESCOPE_BUILD_GUI AND QT_FOUND)
    # Qt client of the acquisition service RPC (no GUI dependency).
    add_library(hantek_acquisition_client STATIC
        ${PROJECT_SOURCE_DIR}/include/hantek/presentation/acquisition_client.hpp
        presentation/acquisition_client.cpp
        ${PROJECT_SOURCE_DIR}/include/hantek/presentation/service_link.hpp
        presentation/service_link.cpp
        ${PROJECT_SOURCE_DIR}/include/hantek/presentation/remote_view.hpp
        presentation/remote_view.cpp
    )
    set_target_properties(hantek_acquisition_client PROPERTIES AUTOMOC ON)
    target_link_libraries(hantek_acquisition_client PUBLIC hantek_core Qt${QT_VERSION_MAJOR}::Network)

    if(TARGET Qt${QT_VERSION_MAJOR}::Concurrent)
        add_library(hantek_presentation STATIC
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/oscilloscope_controller.hpp
            ${PROJECT_SOURCE_DIR}/include/hantek/storage/report_generator.hpp
            presentation/oscilloscope_controller.cpp
            presentation/oscilloscope_controller_service.cpp
            presentation/oscilloscope_controller_replay.cpp
            presentation/oscilloscope_controller_analysis.cpp
            presentation/oscilloscope_controller_generator.cpp
            presentation/oscilloscope_controller_session.cpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/spectrum_engine.hpp
            presentation/spectrum_engine.cpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/math_engine.hpp
            presentation/math_engine.cpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/channel_window.hpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/xy_engine.hpp
            presentation/xy_engine.cpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/cursor_engine.hpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/reference_store.hpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/reference_channel.hpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/interface_preferences.hpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/recording_settings.hpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/replay_session.hpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/automotive_diagnostics.hpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/session_sections.hpp
            presentation/session_sections.cpp
            presentation/automotive_diagnostics.cpp
            presentation/replay_session.cpp
            presentation/interface_preferences.cpp
            presentation/reference_channel.cpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/generator_output.hpp
            presentation/generator_output.cpp
            presentation/cursor_engine.cpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/replay_frames.hpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/replay_state.hpp
            ${PROJECT_SOURCE_DIR}/include/hantek/presentation/generator_controller.hpp
            presentation/generator_controller.cpp
            presentation/replay_frames.cpp
            storage/report_generator.cpp
        )
        set_target_properties(hantek_presentation PROPERTIES AUTOMOC ON)
        target_link_libraries(hantek_presentation PUBLIC
            hantek_core
            hantek_recording
            hantek_usb
            hantek_acquisition_client
            Qt${QT_VERSION_MAJOR}::Gui
            Qt${QT_VERSION_MAJOR}::Network
            Qt${QT_VERSION_MAJOR}::Concurrent
        )
    endif()
endif()
