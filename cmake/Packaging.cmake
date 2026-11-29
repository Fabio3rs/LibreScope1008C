set(CPACK_PACKAGE_NAME "LibreScope1008C")
set(CPACK_PACKAGE_VENDOR "LibreScope Project")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Osciloscopio Automotivo Hantek 1008C Nativo em C++23 e Qt Quick")
set(CPACK_PACKAGE_VERSION_MAJOR "${PROJECT_VERSION_MAJOR}")
set(CPACK_PACKAGE_VERSION_MINOR "${PROJECT_VERSION_MINOR}")
set(CPACK_PACKAGE_VERSION_PATCH "${PROJECT_VERSION_PATCH}")

if(EXISTS "${PROJECT_SOURCE_DIR}/LICENSE")
    set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")
endif()
if(EXISTS "${PROJECT_SOURCE_DIR}/README.md")
    set(CPACK_RESOURCE_FILE_README "${PROJECT_SOURCE_DIR}/README.md")
endif()

if(WIN32)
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

include(CPack)
