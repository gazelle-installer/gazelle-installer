cmake_minimum_required(VERSION 3.31 FATAL_ERROR)
include(build.cmake)

project(minstall
	VERSION 6.0
	DESCRIPTION "Gazelle Installer for antiX Linux and MX Linux"
	LANGUAGES CXX
)

option(USE_ZXCVBN "Use zxcvbn for password strength estimation" ON)
set(GAZELLE_VERSION_SOURCE "debian_changelog" CACHE STRING
	"Source for VERSION compile definition: debian_changelog or tag"
)
set_property(CACHE GAZELLE_VERSION_SOURCE PROPERTY STRINGS debian_changelog tag)
set(GAZELLE_VERSION_TAG "" CACHE STRING
	"Explicit tag version (used when GAZELLE_VERSION_SOURCE=tag)"
)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Concurrent LinguistTools)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 23)
#set(CMAKE_CXX_SCAN_FOR_MODULES ON)

qt_standard_project_setup()
add_subdirectory(qtui)

qt_wrap_ui(wizard_ui meinstall.ui)
add_library(installer-wizard OBJECT
    meinstall.ui ${wizard_ui}
	autopart.cpp autopart.h
	base.cpp base.h
	bootman.cpp bootman.h
	checkmd5.cpp checkmd5.h
	core.cpp core.h
	crypto.cpp crypto.h
	minstall.cpp minstall.h wizardhost.h wizardsteps.h
	mprocess.cpp mprocess.h
	msettings.cpp msettings.h
	mtreeview.cpp mtreeview.h
    src/ui/wizardshell.cpp src/ui/wizardshell.h
    src/ui/qtshell.cpp src/ui/qtshell.h
    src/ui/tuishell.cpp src/ui/tuishell.h
    src/ui/context.cpp src/ui/context.h
    src/ui/qmessagebox.cpp src/ui/qmessagebox.h
    src/ui/tuitreetable.cpp src/ui/tuitreetable.h
    src/ui/itemeditor.h
    src/ui/formpage.cpp src/ui/formpage.h
    src/ui/qtform.cpp src/ui/qtform.h
    src/ui/tuiform.cpp src/ui/tuiform.h
    src/ui/tuipartitions.cpp src/ui/tuipartitions.h
	oobe.cpp oobe.h
	partman.cpp partman.h
	passedit.cpp passedit.h
	replacer.cpp replacer.h
	swapman.cpp swapman.h
	throbber.h throbber.cpp
	images.qrc
)
qt_add_executable(minstall app.cpp)
target_link_libraries(minstall PRIVATE installer-wizard)
#target_sources(minstall PRIVATE FILE_SET CXX_MODULES FILES
#	TODO: add files that are C++20 modules.
#)

target_include_directories(installer-wizard PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(installer-wizard PUBLIC
	Qt::Core
	Qt::Gui
	Qt::Widgets
	Qt::Concurrent
	qtui
)

if(USE_ZXCVBN)
	target_link_libraries(installer-wizard PUBLIC zxcvbn)
	target_compile_definitions(installer-wizard PRIVATE WITH_ZXCVBN)
endif()

build_compilation_setup(installer-wizard)
build_compilation_setup(minstall)
if(GAZELLE_VERSION_TAG STREQUAL "")
	build_version_definition(minstall VERSION
		SOURCE "${GAZELLE_VERSION_SOURCE}"
	)
else()
	build_version_definition(minstall VERSION
		SOURCE "${GAZELLE_VERSION_SOURCE}"
		TAG "${GAZELLE_VERSION_TAG}"
	)
endif()
build_translation_files(minstall translations)

target_compile_definitions(installer-wizard PUBLIC
	QT_DISABLE_DEPRECATED_UP_TO=0x060800
	CODEBASE_VERSION="${PROJECT_VERSION}"
)

set_target_properties(installer-wizard minstall PROPERTIES AUTOUIC OFF)

option(BUILD_TESTING "Build the wizard navigation tests" OFF)
if(BUILD_TESTING)
    enable_testing()
    add_executable(test-wizard tests/wizard.cpp tests/tuitreetable.cpp)
    set_target_properties(test-wizard PROPERTIES AUTOUIC OFF)
    target_link_libraries(test-wizard PRIVATE installer-wizard)
    build_compilation_setup(test-wizard)
    foreach(frontend IN ITEMS qt tui)
        foreach(mode IN ITEMS regular oem oobe)
            add_test(NAME wizard-${frontend}-${mode} COMMAND test-wizard ${frontend} ${mode})
            set_tests_properties(wizard-${frontend}-${mode} PROPERTIES
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen;TZ=Etc/UTC" TIMEOUT 20)
        endforeach()
    endforeach()
endif()

include(GNUInstallDirs)
install(TARGETS minstall
	RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
