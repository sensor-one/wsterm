cmake_minimum_required(VERSION 3.1)

project(kxterm LANGUAGES C CXX)

set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_definitions(-DQTERM_LIBRARY)

find_package(Qt5 COMPONENTS Core Gui Widgets REQUIRED)
set(LIBVTERM_SOURCES
    libvterm/src/encoding.c
    libvterm/src/keyboard.c
    libvterm/src/mouse.c
    libvterm/src/parser.c
    libvterm/src/pen.c
    libvterm/src/screen.c
    libvterm/src/state.c
    libvterm/src/unicode.c
    libvterm/src/vterm.c
)

set(SOURCE_FILES
    ${LIBVTERM_SOURCES}
    qkxhistory.cpp
    qkxkeytranslator.cpp
    qkxkeytranslatormodel.cpp
    qkxscreen.cpp
    qkxtermitem.cpp
    qkxutils.cpp
    qkxview.cpp    
    qkxtermwidget.cpp
    qkxcolorschema.cpp
    qkxoutputhighlighter.cpp
    qkxsearch.cpp
    qvteimpl.cpp
    qkxechoinput.cpp
    qkxbackgroundimagerender.cpp
    qkxcombinekeyactiondialog.cpp
    qkxshortcutinputdialog.cpp
)

set(HAEDER_FILES
    qkxhistory.h
    qkxkeytranslator.h
    qkxkeytranslatormodel.h
    qkxscreen.h
    qkxtermitem.h
    qkxutils.h
    qkxview.h
    qkxtermwidget.h
    qkxcolorschema.h
    qkxoutputhighlighter.h
    qkxsearch.h
    qvtedef.h
    qvteimpl.h
    qkxechoinput.h
    qkxbackgroundimagerender.h
    qkxcombinekeyactiondialog.h
    qkxshortcutinputdialog.h
    qkxterm_share.h
)

set(OTHER_FILES
    qkxsearch.ui
    qkxcombinekeyactiondialog.ui
    qkxshortcutinputdialog.ui
)

add_library(${PROJECT_NAME} SHARED ${SOURCE_FILES} ${HAEDER_FILES} ${OTHER_FILES})

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/libvterm/include
    ${CMAKE_CURRENT_SOURCE_DIR}/libvterm/src
)
target_compile_definitions(${PROJECT_NAME} PRIVATE
    $<$<OR:$<CONFIG:Debug>,$<CONFIG:RelWithDebInfo>>:QT_QML_DEBUG>
    $<$<C_COMPILER_ID:MSVC>:_CRT_SECURE_NO_WARNINGS>
)
target_link_libraries(${PROJECT_NAME} Qt5::Core Qt5::Gui Qt5::Widgets)

install(TARGETS ${PROJECT_NAME}
       RUNTIME DESTINATION ${RUNTIME_OUTPUT_DIRECTORY}
       LIBRARY DESTINATION ${LIBRARY_OUTPUT_DIRECTORY}
       ARCHIVE DESTINATION ${ARCHIVE_OUTPUT_DIRECTORY}
)
