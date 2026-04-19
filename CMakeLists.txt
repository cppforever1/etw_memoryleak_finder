cmake_minimum_required(VERSION 3.14.0)

# set the project name and version as variables
set(PROJECT_NAME etw_memory_leak_finder)
set(PROJECT_VERSION 0.1.0)

# cpp20
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)
set(CMAKE_CXX_EXTENSIONS OFF)

project(${PROJECT_NAME} VERSION ${PROJECT_VERSION} LANGUAGES C CXX)

add_subdirectory(spdlog)

option(ETW_MLF_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

add_library(etw_memory_leak_finder_core
	src/allocation_tracker.cpp
	src/cli_options.cpp
	src/heap_event_parser.cpp
	src/symbol_resolver.cpp
)
target_include_directories(etw_memory_leak_finder_core PUBLIC include)
target_link_libraries(etw_memory_leak_finder_core PUBLIC dbghelp spdlog::spdlog)

if(MSVC)
	target_compile_options(etw_memory_leak_finder_core PRIVATE /W4 /permissive- /EHsc /utf-8 /Zc:__cplusplus)
else()
	target_compile_options(etw_memory_leak_finder_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(ETW_MLF_WARNINGS_AS_ERRORS)
	if(MSVC)
		target_compile_options(etw_memory_leak_finder_core PRIVATE /WX)
	else()
		target_compile_options(etw_memory_leak_finder_core PRIVATE -Werror)
	endif()
endif()

add_executable(${PROJECT_NAME} main.cpp)
target_include_directories(${PROJECT_NAME} PRIVATE include)
target_link_libraries(${PROJECT_NAME} PRIVATE advapi32 etw_memory_leak_finder_core)

include(CTest)
enable_testing()

add_executable(etw_memory_leak_finder_tests tests/heap_core_tests.cpp)
target_include_directories(etw_memory_leak_finder_tests PRIVATE include)
target_link_libraries(etw_memory_leak_finder_tests PRIVATE etw_memory_leak_finder_core)
add_test(NAME heap_core_tests COMMAND etw_memory_leak_finder_tests)

set(CPACK_PROJECT_NAME ${PROJECT_NAME})
set(CPACK_PROJECT_VERSION ${PROJECT_VERSION})
include(CPack)
