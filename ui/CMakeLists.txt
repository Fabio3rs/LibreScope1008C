add_library(hantek_widgets STATIC
    main_window.cpp
    main_window.hpp
    waveform_view.cpp
    waveform_view.hpp
)
set_target_properties(hantek_widgets PROPERTIES AUTOMOC ON)
target_include_directories(hantek_widgets PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(hantek_widgets PUBLIC
    hantek_core
    hantek_usb
    Qt${QT_VERSION_MAJOR}::Widgets
)

add_executable(hantek_gui main.cpp)
target_link_libraries(hantek_gui PRIVATE hantek_widgets)
