target_sources(minstall PRIVATE
	app.cpp
	automountguard.cpp automountguard.h
	autopart.cpp autopart.h
	base.cpp base.h
	bootman.cpp bootman.h
	checkmd5.cpp checkmd5.h
	core.cpp core.h
	crypto.cpp crypto.h
	minstall.cpp minstall.h
	mprocess.cpp mprocess.h
	msettings.cpp msettings.h
	oobe.cpp oobe.h
	partman.cpp partman.h
	replacer.cpp replacer.h
	swapman.cpp swapman.h
)
#target_sources(minstall PRIVATE FILE_SET CXX_MODULES FILES
#	TODO: add files that are C++20 modules.
#)

target_include_directories(minstall PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_subdirectory(ui)