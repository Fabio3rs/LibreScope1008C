include(CTest)

option(LIBRESCOPE_BUILD_GUI "Build optional Qt frontends when Qt is available" ON)
option(ENABLE_SANITIZERS "Instrument LibreScope and its tests with available sanitizers" OFF)
option(LIBRESCOPE_BUILD_BENCHMARKS "Build optional benchmark targets" OFF)
option(LIBRESCOPE_TEST_PYTHON_TOOLS "Register tests for Python tooling" OFF)
option(LIBRESCOPE_BUILD_FUZZERS "Build optional libFuzzer targets" OFF)
option(LIBRESCOPE_USE_SYSTEM_GTEST "Use an external GoogleTest installation instead of vendor/googletest" OFF)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

if(ENABLE_SANITIZERS)
    include(Sanitizers)
endif()

add_library(librescope_build_options INTERFACE)

if(MSVC)
    target_compile_options(librescope_build_options INTERFACE /W4 /permissive- /utf-8)
    target_compile_definitions(librescope_build_options INTERFACE NOMINMAX)
else()
    target_compile_options(librescope_build_options INTERFACE -Wall -Wextra)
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
        target_compile_options(librescope_build_options INTERFACE -mincoming-stack-boundary=2 -mpreferred-stack-boundary=4)
    endif()
endif()
