add_executable(amr_validator amr_validator.cpp)
target_link_libraries(amr_validator PRIVATE hantek_core)

add_executable(hantek_cli hantek_cli.cpp)
target_link_libraries(hantek_cli PRIVATE hantek_core hantek_usb)

add_executable(librescope_acqd librescope_acqd.cpp)
target_link_libraries(librescope_acqd PRIVATE librescope_headless)

add_executable(librescope_recovery librescope_recovery.cpp)
target_link_libraries(librescope_recovery PRIVATE hantek_recording)

add_executable(librescope_export librescope_export.cpp)
target_link_libraries(librescope_export PRIVATE hantek_recording)

add_executable(librescope_doctor librescope_doctor.cpp)
target_link_libraries(librescope_doctor PRIVATE hantek_core hantek_usb)

if(WIN32)
    target_link_libraries(librescope_doctor PRIVATE setupapi cfgmgr32)
    add_executable(librescope_driver librescope_driver.cpp)
    target_link_libraries(librescope_driver PRIVATE setupapi cfgmgr32 librescope_build_options)
    if(MINGW)
        target_link_options(hantek_cli PRIVATE -municode)
        target_link_options(librescope_acqd PRIVATE -municode)
        target_link_options(librescope_recovery PRIVATE -municode)
        target_link_options(librescope_export PRIVATE -municode)
    endif()
endif()

# Differential probes for vendor PE32 DLLs. They load the DLLs at run time
# from user-supplied paths and are never installed.
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    add_executable(vendor_meas_probe vendor_meas_probe.cpp)
    target_link_libraries(vendor_meas_probe PRIVATE librescope_build_options)
    add_executable(vendor_fft_probe vendor_fft_probe.cpp)
    target_link_libraries(vendor_fft_probe PRIVATE hantek_core)
endif()
