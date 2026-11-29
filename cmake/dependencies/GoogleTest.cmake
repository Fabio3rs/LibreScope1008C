if(LIBRESCOPE_USE_SYSTEM_GTEST)
    find_package(GTest CONFIG REQUIRED)
else()
    set(LIBRESCOPE_GTEST_SOURCE_DIR "${PROJECT_SOURCE_DIR}/vendor/googletest")
    if(NOT EXISTS "${LIBRESCOPE_GTEST_SOURCE_DIR}/CMakeLists.txt")
        message(FATAL_ERROR
            "GoogleTest submodule not found at ${LIBRESCOPE_GTEST_SOURCE_DIR}. "
            "Run 'git submodule update --init --recursive', or configure with "
            "-DBUILD_TESTING=OFF or -DLIBRESCOPE_USE_SYSTEM_GTEST=ON.")
    endif()
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    add_subdirectory("${LIBRESCOPE_GTEST_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/_deps/googletest" EXCLUDE_FROM_ALL)
endif()
