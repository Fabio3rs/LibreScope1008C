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
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static -static-libgcc -static-libstdc++")
    endif()
endif()

# Fallback for Windows bundled libusb-1.0.30
if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libusb-1.0.30")
    set(LIBUSB_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/libusb-1.0.30/include")
    if (WIN32)
        if (CMAKE_SIZEOF_VOID_P EQUAL 8)
            set(LIBUSB_LIBRARIES "${CMAKE_CURRENT_SOURCE_DIR}/libusb-1.0.30/MinGW64/static/libusb-1.0.a")
        else()
            set(LIBUSB_LIBRARIES "${CMAKE_CURRENT_SOURCE_DIR}/libusb-1.0.30/MinGW32/static/libusb-1.0.a")
        endif()
        set(LIBUSB_FOUND TRUE)
    endif()
endif()

include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${LIBUSB_INCLUDE_DIRS}
)

# Core static library
add_library(hantek_core STATIC
    src/backends/simulated_device.cpp
    src/automotive/preset_database.cpp
)
target_include_directories(hantek_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${LIBUSB_INCLUDE_DIRS}
)

# USB compatibility shim for legacy MSVCRT libusb on MinGW
if (WIN32)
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

# Executables
add_executable(amr_validator tools/amr_validator.cpp)
target_link_libraries(amr_validator PRIVATE hantek_core)

add_executable(hantek_cli tools/hantek_cli.cpp ${USB_COMPAT_OBJ})
target_link_libraries(hantek_cli PRIVATE hantek_core hantek_usb)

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

# GoogleTest suite if available
if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/googletest/googletest")
    add_executable(test_gtest_all
        tests/gtest_main.cpp
        vendor/googletest/googletest/src/gtest-all.cc
        ${USB_COMPAT_OBJ}
    )
    target_include_directories(test_gtest_all PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${LIBUSB_INCLUDE_DIRS}
        ${CMAKE_CURRENT_SOURCE_DIR}/vendor/googletest/googletest/include
        ${CMAKE_CURRENT_SOURCE_DIR}/vendor/googletest/googletest
    )
    target_link_libraries(test_gtest_all PRIVATE hantek_core hantek_usb)
    add_test(NAME GoogleTestSuite COMMAND test_gtest_all WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
