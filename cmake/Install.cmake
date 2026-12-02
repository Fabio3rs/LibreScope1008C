include(GNUInstallDirs)

set(librescope_license_dir "${CMAKE_INSTALL_DATADIR}/librescope/licenses")
install(FILES LICENSE DESTINATION "${librescope_license_dir}")
install(FILES vendor/json11/LICENSE.txt DESTINATION "${librescope_license_dir}" RENAME json11-LICENSE.txt)
install(FILES tools/run_manual_soak.py tools/audit_soak_manifest.py docs/goal/manual-usb-soak.md
    DESTINATION "${CMAKE_INSTALL_DATADIR}/librescope/soak")

if(WIN32 AND LIBRESCOPE_USB_RUNTIME_FILES)
    install(FILES ${LIBRESCOPE_USB_RUNTIME_FILES} DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES vendor/libusb/COPYING DESTINATION "${librescope_license_dir}" RENAME libusb-COPYING.txt)
endif()

if(MINGW AND LIBRESCOPE_USB_RUNTIME_FILES)
    get_filename_component(mingw_root "${LIBRESCOPE_COMPILER_BIN}" DIRECTORY)
    foreach(component gcc winpthreads)
        if(IS_DIRECTORY "${mingw_root}/licenses/${component}")
            install(DIRECTORY "${mingw_root}/licenses/${component}" DESTINATION "${librescope_license_dir}/mingw")
        endif()
    endforeach()
endif()

install(TARGETS
    hantek_cli
    librescope_acqd
    librescope_recovery
    librescope_export
    librescope_doctor
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if(TARGET hantek_quick)
    install(TARGETS hantek_quick RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    if(WIN32)
        install(DIRECTORY vendor/qt/ DESTINATION "${librescope_license_dir}/qt")
        get_target_property(qt_qmake Qt${QT_VERSION_MAJOR}::qmake IMPORTED_LOCATION)
        get_filename_component(qt_bin "${qt_qmake}" DIRECTORY)
        find_program(LIBRESCOPE_WINDEPLOYQT windeployqt HINTS "${qt_bin}" NO_DEFAULT_PATH REQUIRED)
        string(CONFIGURE [=[
            execute_process(
                COMMAND "@LIBRESCOPE_WINDEPLOYQT@" --qmldir "@PROJECT_SOURCE_DIR@/qml"
                    "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/@CMAKE_INSTALL_BINDIR@/hantek_quick.exe"
                COMMAND_ERROR_IS_FATAL ANY
            )
        ]=] qt_install_deployment @ONLY)
        install(CODE "${qt_install_deployment}")
    endif()
endif()

if(TARGET librescope_driver)
    install(TARGETS librescope_driver RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES installer/windows/install_driver_win.ps1 installer/windows/hantek1008c_winusb.inf
        DESTINATION ${CMAKE_INSTALL_DATADIR}/librescope/windows)
endif()

if(UNIX AND NOT APPLE)
    install(FILES udev/99-hantek1008c.rules DESTINATION ${CMAKE_INSTALL_DATADIR}/librescope/udev)
    install(PROGRAMS udev/install_udev.sh DESTINATION ${CMAKE_INSTALL_DATADIR}/librescope/udev)
    # systemd units are installed but never enabled; starting them is the operator's choice.
    # Render them at install time: CPack installs under /usr whatever prefix was configured.
    install(CODE "
        set(LIBRESCOPE_BINDIR \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}\")
        foreach(unit librescope-record@.service librescope-serve.service)
            configure_file(\"${PROJECT_SOURCE_DIR}/installer/linux/systemd/\${unit}.in\"
                \"${CMAKE_BINARY_DIR}/systemd/\${unit}\" @ONLY)
        endforeach()
        file(INSTALL DESTINATION \"\${CMAKE_INSTALL_PREFIX}/lib/systemd/system\" TYPE FILE
            FILES \"${CMAKE_BINARY_DIR}/systemd/librescope-record@.service\")
        file(INSTALL DESTINATION \"\${CMAKE_INSTALL_PREFIX}/lib/systemd/user\" TYPE FILE
            FILES \"${CMAKE_BINARY_DIR}/systemd/librescope-serve.service\")
    ")
    install(FILES installer/linux/systemd/record.conf.example DESTINATION ${CMAKE_INSTALL_DATADIR}/librescope/systemd)
    if(TARGET hantek_quick)
        # Menu launcher: without it a touch-only Pi needs a terminal to open the
        # GUI, and only a session launch carries DESKTOP_SESSION for wayfire.
        install(FILES installer/linux/librescope-quick.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    endif()
endif()
