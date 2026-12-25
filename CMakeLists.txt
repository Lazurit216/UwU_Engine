cmake_minimum_required(VERSION 3.20)
project(UwU_Engine VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_C_STANDARD 17)      
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)  

set(CMAKE_SKIP_INSTALL_RULES TRUE)
set(BUILD_TESTING OFF CACHE BOOL "Disable tests" FORCE)
set(CMAKE_SUPPRESS_REGENERATION TRUE)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set_property(GLOBAL PROPERTY PREDEFINED_TARGETS_FOLDER "CMake Utils")

set(PLATFORM "x64")

if(DEFINED CMAKE_VS_PLATFORM_NAME AND NOT "${CMAKE_VS_PLATFORM_NAME}" STREQUAL "")
    set(PLATFORM "${CMAKE_VS_PLATFORM_NAME}")
endif()

message(STATUS "PLATFORM = ${PLATFORM}")
message(STATUS "CMAKE_VS_PLATFORM_NAME = ${CMAKE_VS_PLATFORM_NAME}")
message(STATUS "CMAKE_GENERATOR_PLATFORM = ${CMAKE_GENERATOR_PLATFORM}")

option(UWU_ENABLE_TRACY "Enable Tracy profiling in UwU Engine" OFF)
set(UWU_BUILD_SUFFIX "")
if(UWU_ENABLE_TRACY)
    set(UWU_BUILD_SUFFIX "-Tracy")
    set(TRACY_ENABLE ON)
    set(TRACY_STATIC ON)
    set(TRACY_ONLY_LOCALHOST ON)
    set(TRACY_NO_BROADCAST ON)
    # Retain startup events so the viewer can capture scene loading.
    set(TRACY_ON_DEMAND OFF)
    add_subdirectory(ExternalLibs/Tracy EXCLUDE_FROM_ALL)
endif()

set(UWU_ARTIFACT_ROOT "${CMAKE_SOURCE_DIR}" CACHE PATH "Root for engine binaries and intermediate files")
set(OUTPUT_DIR "${UWU_ARTIFACT_ROOT}/bin/$<CONFIG>-${PLATFORM}${UWU_BUILD_SUFFIX}")
set(INT_DIR "${UWU_ARTIFACT_ROOT}/bin-int/$<CONFIG>-${PLATFORM}${UWU_BUILD_SUFFIX}")

set(ENKITS_BUILD_C_INTERFACE OFF)
set(ENKITS_BUILD_EXAMPLES OFF)
set(ENKITS_BUILD_SHARED OFF)
add_subdirectory(ExternalLibs/enkiTS-1.12 EXCLUDE_FROM_ALL)

set(LUA_SRC "${CMAKE_SOURCE_DIR}/ExternalLibs/lua-5.4.9/src")
file(GLOB LUA_CORE CONFIGURE_DEPENDS "${LUA_SRC}/*.c")
list(REMOVE_ITEM LUA_CORE "${LUA_SRC}/lua.c" "${LUA_SRC}/luac.c")
add_library(uwu_lua STATIC ${LUA_CORE})
target_include_directories(uwu_lua PUBLIC "${LUA_SRC}")
set_target_properties(uwu_lua PROPERTIES FOLDER "ExternalLibs")

add_subdirectory(UwU_Engine)
add_subdirectory(Sandbox)

if(MSVC)
    foreach(target UwU_Engine Sandbox)
        target_compile_options(${target} PRIVATE $<$<CONFIG:Release>:/Zi>)
        target_link_options(${target} PRIVATE $<$<CONFIG:Release>:/DEBUG:FULL>
            $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>
            "$<$<CONFIG:Release>:/PDBALTPATH:$<TARGET_PDB_FILE_NAME:${target}>>")
    endforeach()
    add_custom_target(ReleaseFiles DEPENDS Sandbox
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/Symbols"
        COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_PDB_FILE:Sandbox>"
            "$<TARGET_PDB_FILE:UwU_Engine>" "${CMAKE_BINARY_DIR}/Symbols"
        VERBATIM)
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/build.json"
        CONTENT "{\"buildId\":\"${UWU_BUILD_ID}\",\"sha\":\"${UWU_BUILD_SHA}\"}\n")
endif()

set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT Sandbox)
