find_path(NCURSESW_INCLUDE_DIR ncurses.h PATH_SUFFIXES ncursesw REQUIRED)
find_library(NCURSESW_LIBRARY ncursesw REQUIRED)

add_library(qtui STATIC
    include/qtui/widget.h
    include/qtui/tmessagebox.h
    include/qtui/tcheckbox.h
    include/qtui/tradiobutton.h
    include/qtui/tpushbutton.h
    include/qtui/tlineedit.h
    include/qtui/tcombobox.h
    src/terminalinput.cpp
    src/displaytext.cpp
    src/widget.cpp
    src/tmessagebox.cpp
    src/tcheckbox.cpp
    src/tradiobutton.cpp
    src/tpushbutton.cpp
    src/tlineedit.cpp
    src/tcombobox.cpp
)

target_include_directories(qtui
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${NCURSESW_INCLUDE_DIR}
)

target_link_libraries(qtui
    PUBLIC
        Qt6::Core
        ${NCURSESW_LIBRARY}
)

target_compile_options(qtui PRIVATE
    -Wall -Wextra -Wpedantic
)
