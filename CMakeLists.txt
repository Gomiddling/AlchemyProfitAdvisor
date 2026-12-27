cmake_minimum_required(VERSION 3.21)

project(
    AlchemyProfitAdvisor
    VERSION 1.1.4
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Standalone unit test for the global profit optimizer (no Skyrim/CommonLib dependency).
add_executable(optimizer_test
    src/Optimizer.cpp
    tests/optimizer_test.cpp
)
target_include_directories(optimizer_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(MSVC)
    target_compile_options(optimizer_test PRIVATE /W4 /utf-8 /EHsc)
endif()

add_executable(benchmark tests/benchmark.cpp src/Optimizer.cpp)
target_include_directories(benchmark PRIVATE src)
enable_testing()
add_test(NAME benchmark COMMAND benchmark)
add_test(NAME optimizer COMMAND optimizer_test)

foreach(test IN ITEMS guard enumeration continuity)
    add_executable(${test}_test tests/${test}_test.cpp)
    target_include_directories(${test}_test PRIVATE src)
    add_test(NAME ${test} COMMAND ${test}_test)
endforeach()
target_sources(continuity_test PRIVATE src/Optimizer.cpp)
target_sources(enumeration_test PRIVATE src/Optimizer.cpp)

if(WIN32)
    add_executable(persistence_test tests/persistence_test.cpp)
    if(MSVC)
        target_compile_options(persistence_test PRIVATE /utf-8 /EHsc)
    endif()
    add_test(NAME persistence COMMAND persistence_test)
endif()

option(BUILD_SKSE_PLUGIN "Build AlchemyProfitAdvisor.dll SKSE64 plugin" ON)
if(BUILD_SKSE_PLUGIN)
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
    set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
    set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
    set(SKSE_SUPPORT_XBYAK OFF CACHE BOOL "" FORCE)
    set(COMMONLIB_ENABLE_IPO OFF CACHE BOOL "" FORCE)

    set(APA_EXTERN "${CMAKE_CURRENT_SOURCE_DIR}/extern" CACHE PATH "Dependency directory")
    add_subdirectory("${APA_EXTERN}/CommonLibSSE-NG" "${CMAKE_BINARY_DIR}/CommonLibSSE-NG" EXCLUDE_FROM_ALL)
    include("${APA_EXTERN}/CommonLibSSE-NG/cmake/CommonLibSSE.cmake")

    add_commonlibsse_plugin(${PROJECT_NAME}
        NAME "${PROJECT_NAME}"
        AUTHOR "Antigravity"
        VERSION "${PROJECT_VERSION}"
        USE_ADDRESS_LIBRARY
        SOURCES
            src/main.cpp
            src/Config.cpp
            src/Blacklist.cpp
            src/Optimizer.cpp
            src/PotionValue.cpp
            src/AlchemyHook.cpp
    )

    target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)
    set_source_files_properties(src/Optimizer.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

    if(MSVC)
        target_compile_options(${PROJECT_NAME} PRIVATE /W3 /utf-8 /EHsc)
    endif()
endif()

