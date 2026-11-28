
add_compile_options(-Wextra -Wall -Wno-float-conversion)


set (CMAKE_AUTOMOC ON)
set (CMAKE_AUTORCC OFF)
set (CMAKE_AUTOUIC ON)
find_package(Qt6 COMPONENTS Widgets Network REQUIRED)
set (QT_VERSION 6)

add_executable(mrpcqt mrpcqt.cpp mrpcqt.h mainwindow.ui
        mrpcEventLoop.cpp mrpcEventLoop.h
)
target_include_directories(mrpcqt PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(mrpcqt mobs Qt6::Widgets Qt6::Network)
