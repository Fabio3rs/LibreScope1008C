cmake_minimum_required(VERSION 3.20)
project(Hantek1008c VERSION 1.0.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Compiler & Linker options
if (MSVC)
    add_compile_options(/W4 /permissive-)
else()
    add_compile_options(-Wall -Wextra)
    if (MINGW)
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static-libgcc -static-libstdc++")
    endif()
endif()

# libusb detection: Bundled for Windows MinGW, System/pkg-config for Linux
if (WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libusb-1.0.30")
    set(LIBUSB_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/libusb-1.0.30/include")
    if (CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(LIBUSB_LIBRARIES "${CMAKE_CURRENT_SOURCE_DIR}/libusb-1.0.30/MinGW64/static/libusb-1.0.a")
    else()
        set(LIBUSB_LIBRARIES "${CMAKE_CURRENT_SOURCE_DIR}/libusb-1.0.30/MinGW32/static/libusb-1.0.a")
    endif()
    set(LIBUSB_FOUND TRUE)
else()
    find_package(PkgConfig QUIET)
    if (PKG_CONFIG_FOUND)
        pkg_check_modules(LIBUSB QUIET libusb-1.0)
    endif()
    if (NOT LIBUSB_FOUND)
        find_path(LIBUSB_INCLUDE_DIRS libusb.h PATH_SUFFIXES libusb-1.0)
        find_library(LIBUSB_LIBRARIES NAMES usb-1.0 libusb-1.0)
        if (LIBUSB_INCLUDE_DIRS AND LIBUSB_LIBRARIES)
            set(LIBUSB_FOUND TRUE)
        endif()
    endif()
endif()

include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
if (LIBUSB_INCLUDE_DIRS)
    include_directories(SYSTEM ${LIBUSB_INCLUDE_DIRS})
endif()

# Core static library
add_library(hantek_core STATIC
    src/backends/simulated_device.cpp
    src/automotive/preset_database.cpp
    src/automotive/ignition_analyzer.cpp
    src/dsp/fft_processor.cpp
)
target_include_directories(hantek_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${LIBUSB_INCLUDE_DIRS}
)

# Recording & Headless Datalogging static library
add_library(hantek_recording STATIC
    src/recording/capture_writer.cpp
    src/recording/capture_reader.cpp
    src/recording/session_telemetry.cpp
)
target_include_directories(hantek_recording PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(hantek_recording PUBLIC hantek_core)

# USB compatibility shim for legacy MSVCRT libusb on MinGW 32-bit
if (WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    add_library(usb_compat OBJECT src/backends/usb_compat.cpp)
    set(USB_COMPAT_OBJ $<TARGET_OBJECTS:usb_compat>)
else()
    set(USB_COMPAT_OBJ "")
endif()

# USB backend library
add_library(hantek_usb STATIC src/backends/usb_device.cpp)
target_include_directories(hantek_usb PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${LIBUSB_INCLUDE_DIRS}
)
if (LIBUSB_FOUND)
    target_link_libraries(hantek_usb PUBLIC ${LIBUSB_LIBRARIES})
endif()

# Executables (CLI e Validador)
add_executable(amr_validator tools/amr_validator.cpp)
target_link_libraries(amr_validator PRIVATE hantek_core)

add_executable(hantek_cli tools/hantek_cli.cpp ${USB_COMPAT_OBJ})
target_link_libraries(hantek_cli PRIVATE hantek_core hantek_usb)

# Headless Acquisition & Datalogging Daemon
add_executable(librescope_acqd tools/librescope_acqd.cpp ${USB_COMPAT_OBJ})
target_link_libraries(librescope_acqd PRIVATE hantek_core hantek_recording hantek_usb)

# Qt 6 / Qt 5 Graphical Application Support
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(QT NAMES Qt6 Qt5 COMPONENTS Widgets Quick Qml QuickControls2 QUIET)
if (QT_FOUND)
    find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Widgets REQUIRED)
    find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Quick Qml QuickControls2 QUIET)
    message(STATUS "Found Qt ${QT_VERSION_MAJOR} (${QT_VERSION})")

    # 1. Frontend Qt Widgets (Legado preservado)
    add_executable(hantek_gui
        ui/main.cpp
        ui/main_window.cpp
        ui/waveform_view.cpp
        ${USB_COMPAT_OBJ}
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
        ${USB_COMPAT_OBJ}
    )
    target_link_libraries(test_gui_smoke PRIVATE
        hantek_core
        hantek_usb
        Qt${QT_VERSION_MAJOR}::Widgets
    )

    # 2. Frontend Qt Quick / QML com Scene Graph Acelerado
    if (Qt${QT_VERSION_MAJOR}Quick_FOUND AND Qt${QT_VERSION_MAJOR}Qml_FOUND)
        message(STATUS "Configuring Qt Quick Scene Graph frontend (hantek_quick)")

        set(PRESENTATION_SOURCES
            include/hantek/presentation/oscilloscope_controller.hpp
            include/hantek/presentation/generator_controller.hpp
            qml/waveform_scenegraph_item.hpp
            qml/generator_scenegraph_item.hpp
            src/presentation/oscilloscope_controller.cpp
            src/presentation/generator_controller.cpp
            qml/waveform_scenegraph_item.cpp
            qml/generator_scenegraph_item.cpp
            qml/qml.qrc
        )

        add_executable(hantek_quick
            qml/main.cpp
            ${PRESENTATION_SOURCES}
            ${USB_COMPAT_OBJ}
        )
        target_link_libraries(hantek_quick PRIVATE
            hantek_core
            hantek_usb
            Qt${QT_VERSION_MAJOR}::Core
            Qt${QT_VERSION_MAJOR}::Gui
            Qt${QT_VERSION_MAJOR}::Quick
            Qt${QT_VERSION_MAJOR}::Qml
        )
        if (TARGET Qt${QT_VERSION_MAJOR}::QuickControls2)
            target_link_libraries(hantek_quick PRIVATE Qt${QT_VERSION_MAJOR}::QuickControls2)
        endif()

        add_executable(test_quick_smoke
            tests/test_quick_smoke.cpp
            ${PRESENTATION_SOURCES}
            ${USB_COMPAT_OBJ}
        )
        target_link_libraries(test_quick_smoke PRIVATE
            hantek_core
            hantek_usb
            Qt${QT_VERSION_MAJOR}::Core
            Qt${QT_VERSION_MAJOR}::Gui
            Qt${QT_VERSION_MAJOR}::Quick
            Qt${QT_VERSION_MAJOR}::Qml
        )
        if (TARGET Qt${QT_VERSION_MAJOR}::QuickControls2)
            target_link_libraries(test_quick_smoke PRIVATE Qt${QT_VERSION_MAJOR}::QuickControls2)
        endif()

        # Benchmark: QPainter vs. QSGGeometry Scene Graph
        add_executable(benchmark_renderer tests/benchmark_renderer.cpp)
        target_link_libraries(benchmark_renderer PRIVATE hantek_core)
    endif()
endif()

# Testing
enable_testing()

add_executable(test_amr tests/test_amr_parser.cpp)
target_link_libraries(test_amr PRIVATE hantek_core)
add_test(NAME TestAmrParser COMMAND test_amr WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_simulated tests/test_simulated_device.cpp)
target_link_libraries(test_simulated PRIVATE hantek_core)
add_test(NAME TestSimulatedDevice COMMAND test_simulated WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_proto tests/test_protocol.cpp)
target_link_libraries(test_proto PRIVATE hantek_core)
add_test(NAME TestProtocol COMMAND test_proto WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_presets tests/test_automotive_presets.cpp)
target_link_libraries(test_presets PRIVATE hantek_core)
add_test(NAME TestAutomotivePresets COMMAND test_presets WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_dsp_bin tests/test_dsp.cpp)
target_link_libraries(test_dsp_bin PRIVATE hantek_core)
add_test(NAME TestDSP COMMAND test_dsp_bin WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_usb tests/test_usb_device.cpp ${USB_COMPAT_OBJ})
target_link_libraries(test_usb PRIVATE hantek_core hantek_usb)
add_test(NAME TestUsbDevice COMMAND test_usb WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_usb_replay tests/test_usb_replay.cpp ${USB_COMPAT_OBJ})
target_link_libraries(test_usb_replay PRIVATE hantek_core hantek_usb)
add_test(NAME TestUsbReplay COMMAND test_usb_replay WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_capture_rec tests/test_capture_recording.cpp)
target_link_libraries(test_capture_rec PRIVATE hantek_core hantek_recording)
add_test(NAME TestCaptureRecording COMMAND test_capture_rec WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

if (TARGET test_gui_smoke)
    add_test(NAME TestGuiSmoke COMMAND test_gui_smoke WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

if (TARGET test_quick_smoke)
    add_test(NAME TestQuickSmoke COMMAND test_quick_smoke WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

if (TARGET benchmark_renderer)
    add_test(NAME TestBenchmarkRenderer COMMAND benchmark_renderer WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

# GoogleTest suite if available
if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/googletest/googletest")
    add_executable(test_gtest_all
        tests/gtest_main.cpp
        vendor/googletest/googletest/src/gtest-all.cc
        ${USB_COMPAT_OBJ}
    )
    target_include_directories(test_gtest_all PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_include_directories(test_gtest_all SYSTEM PRIVATE
        ${LIBUSB_INCLUDE_DIRS}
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
    set_tests_properties(TestQuickSmoke PROPERTIES TIMEOUT 15)
endif()
if (TARGET benchmark_renderer)
    set_tests_properties(TestBenchmarkRenderer PROPERTIES TIMEOUT 15)
endif()
if (TARGET test_gtest_all)
    set_tests_properties(GoogleTestSuite PROPERTIES TIMEOUT 15)
endif()
