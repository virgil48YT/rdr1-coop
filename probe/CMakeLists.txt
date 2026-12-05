cmake_minimum_required(VERSION 3.20)
project(RDRNetProbe LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "RDRNetProbe requires Windows x64")
endif()

set(RDR_SDK "C:/Users/AlexV/Documents/Codex/2026-12-05/role-objective-you-are-a-senior/work/ScriptHook-example"
    CACHE PATH "ScriptHookRDR SDK directory (needs inc/ and lib/ScriptHookRDR.lib)")
set(MINHOOK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/minhook" CACHE PATH "MinHook source tree")

if(NOT EXISTS "${RDR_SDK}/lib/ScriptHookRDR.lib")
    message(FATAL_ERROR "ScriptHookRDR.lib not found under ${RDR_SDK}")
endif()
if(NOT EXISTS "${MINHOOK_DIR}/include/MinHook.h")
    message(FATAL_ERROR "MinHook not found under ${MINHOOK_DIR}")
endif()

file(GLOB MINHOOK_C "${MINHOOK_DIR}/src/*.c" "${MINHOOK_DIR}/src/hde/*.c")
add_library(minhook STATIC ${MINHOOK_C})
target_include_directories(minhook PUBLIC "${MINHOOK_DIR}/include")
target_include_directories(minhook PRIVATE "${MINHOOK_DIR}/src")
set_target_properties(minhook PROPERTIES LINKER_LANGUAGE CXX)

add_library(RDRNetProbe SHARED src/rdr_net_probe.cpp)
target_include_directories(RDRNetProbe PRIVATE "${RDR_SDK}/inc")
target_link_libraries(RDRNetProbe PRIVATE minhook "${RDR_SDK}/lib/ScriptHookRDR.lib" ws2_32)
set_target_properties(RDRNetProbe PROPERTIES SUFFIX ".asi" PREFIX "")

if(MSVC)
    foreach(target minhook RDRNetProbe)
        target_compile_options(${target} PRIVATE /W4 /utf-8)
    endforeach()
    set_property(TARGET RDRNetProbe PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set_property(TARGET minhook PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
