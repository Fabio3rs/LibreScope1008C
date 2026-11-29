cmake_minimum_required(VERSION 3.20)
project(Hantek1008c VERSION 1.0.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(ProjectOptions)
include(GNUInstallDirs)
include(Dependencies)

add_subdirectory(src)
add_subdirectory(tools)

if(LIBRESCOPE_BUILD_GUI AND QT_FOUND)
    add_subdirectory(ui)
    if(TARGET Qt${QT_VERSION_MAJOR}::Quick AND TARGET Qt${QT_VERSION_MAJOR}::Qml AND TARGET hantek_presentation)
        add_subdirectory(qml)
    endif()
endif()

if(LIBRESCOPE_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

include(Install)
include(Packaging)
