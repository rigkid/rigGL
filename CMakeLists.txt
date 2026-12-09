file(READ "${CMAKE_CURRENT_LIST_DIR}/pack.json" PACK_JSON)
string(JSON PACK_NAME GET "${PACK_JSON}" name)

foreach(_dep IN ITEMS rigRendering)
	if(NOT TARGET ${_dep})
		if(DEFINED RIGKIT_ROOT AND NOT RIGKIT_ROOT STREQUAL "")
			set(_dir "${RIGKIT_ROOT}/packs/${_dep}")
		else()
			set(_dir "${CMAKE_SOURCE_DIR}/packs/${_dep}")
		endif()
		if(EXISTS "${_dir}/CMakeLists.txt")
			add_subdirectory("${_dir}" "${CMAKE_BINARY_DIR}/packs/${_dep}")
		endif()
	endif()
endforeach()

if(NOT TARGET rigRendering)
	message(FATAL_ERROR "${PACK_NAME} needs rigRendering - add it to the app manifest")
endif()

add_library(${PACK_NAME} STATIC
	src/rigGL.cpp
	src/rigGL.h
	src/GlGpuBackend.h
	src/GlGpuBackend.cpp
)
target_link_libraries(${PACK_NAME} PUBLIC rigkit rigRendering)
target_compile_definitions(${PACK_NAME} PUBLIC RIGKIT_HAS_RIGGL=1)
target_include_directories(${PACK_NAME} PUBLIC
	$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/src>
)
message(STATUS "Configured pack: ${PACK_NAME}")
