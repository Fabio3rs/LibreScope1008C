message(STATUS "Configuring Qt Quick Scene Graph frontend (hantek_quick)")

add_library(hantek_quick_frontend STATIC
    waveform_scenegraph_item.hpp
    generator_scenegraph_item.hpp
    capture_maintenance.hpp
    usb_calibration_tool.hpp
    waveform_scenegraph_item.cpp
    generator_scenegraph_item.cpp
    qml.qrc
)
set_target_properties(hantek_quick_frontend PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)
target_include_directories(hantek_quick_frontend PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(hantek_quick_frontend PUBLIC
    hantek_presentation
    Qt${QT_VERSION_MAJOR}::Quick
    Qt${QT_VERSION_MAJOR}::Qml
)
if(TARGET Qt${QT_VERSION_MAJOR}::QuickControls2)
    target_link_libraries(hantek_quick_frontend PUBLIC Qt${QT_VERSION_MAJOR}::QuickControls2)
endif()

add_executable(hantek_quick main.cpp)
add_dependencies(hantek_quick librescope_recovery librescope_acqd)
target_link_libraries(hantek_quick PRIVATE hantek_quick_frontend)
