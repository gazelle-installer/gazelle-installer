# Generic form, dialog and widget toolkit used by the installer pages.
# Defined here so that only src/ui is on its private include path:
# nothing in this library can include installer headers.
add_library(gazelle-ui OBJECT
	choicebinding.h
	context.cpp context.h
	formpage.cpp formpage.h
	itemeditor.h
	msettings.cpp msettings.h
	mtreeview.cpp mtreeview.h
	passedit.cpp passedit.h
	qmessagebox.cpp qmessagebox.h
	qtform.cpp qtform.h
	throbber.cpp throbber.h
	tuiform.cpp tuiform.h
	tuitreetable.cpp tuitreetable.h
)

target_include_directories(gazelle-ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(gazelle-ui PUBLIC
	Qt::Core
	Qt::Gui
	Qt::Widgets
	qtui
)
target_compile_definitions(gazelle-ui PRIVATE QT_DISABLE_DEPRECATED_UP_TO=0x060800)

if(USE_ZXCVBN)
	target_link_libraries(gazelle-ui PRIVATE zxcvbn)
	target_compile_definitions(gazelle-ui PRIVATE WITH_ZXCVBN)
endif()

build_compilation_setup(gazelle-ui)
