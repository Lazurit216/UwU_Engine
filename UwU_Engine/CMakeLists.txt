project(UwU_Engine)

if(MSVC)
    set_source_files_properties(src/Engine/GameState/States/EditorState.cpp PROPERTIES
        COMPILE_OPTIONS "/utf-8" SKIP_PRECOMPILE_HEADERS ON)
endif()

file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

file(GLOB_RECURSE SHADER_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hlsl")
foreach(SHADER ${SHADER_FILES})
    set_source_files_properties(${SHADER} PROPERTIES
        VS_TOOL_OVERRIDE "None"   # tells MSBuild: display only, no compile step
    )
endforeach()
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX "Shaders" FILES ${SHADER_FILES})

add_library(UwU_Engine SHARED ${ENGINE_SOURCES} ${SHADER_FILES})
target_include_directories(UwU_Engine PRIVATE "${CMAKE_SOURCE_DIR}/ExternalLibs")
set_source_files_properties(src/Engine/Audio/Miniaudio.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

set_target_properties(UwU_Engine PROPERTIES
    FOLDER "UwU Engine" 
    RUNTIME_OUTPUT_DIRECTORY   "${OUTPUT_DIR}/UwU_Engine"
    LIBRARY_OUTPUT_DIRECTORY   "${OUTPUT_DIR}/UwU_Engine"
    ARCHIVE_OUTPUT_DIRECTORY   "${OUTPUT_DIR}/UwU_Engine"
    PDB_OUTPUT_DIRECTORY       "${INT_DIR}/UwU_Engine"
    COMPILE_PDB_OUTPUT_DIRECTORY "${INT_DIR}/UwU_Engine"
)

foreach(SOURCE_FILE ${ENGINE_SOURCES})
    # Get path relative to src/
    file(RELATIVE_PATH REL_PATH ${CMAKE_CURRENT_SOURCE_DIR}/src ${SOURCE_FILE})
    
    # Get folder name, e.g. "Core/Application.cpp" -> "Core"
    get_filename_component(SOURCE_DIR ${REL_PATH} DIRECTORY)
    
    if(SOURCE_DIR)
        # Create a filter named after the folder
        source_group("src\\${SOURCE_DIR}" FILES ${SOURCE_FILE})
    else()
        # Files in the src root
        source_group("src" FILES ${SOURCE_FILE})
    endif()
endforeach()

target_include_directories(UwU_Engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(UwU_Engine PRIVATE UWU_BUILD_DLL UWU_PLATFORM_WINDOWS NOMINMAX SOL_ALL_SAFETIES_ON=1)
target_link_libraries(UwU_Engine PRIVATE shell32 enkiTS uwu_lua)
target_include_directories(UwU_Engine PRIVATE "${CMAKE_SOURCE_DIR}/ExternalLibs/sol2 v3.3.0/include")

if(UWU_ENABLE_TRACY)
    target_link_libraries(UwU_Engine PRIVATE Tracy::TracyClient)
endif()

set(UWU_EXTERNAL_LIBS_DIR "${CMAKE_SOURCE_DIR}/ExternalLibs")

set(UWU_IMGUI_DIR "${UWU_EXTERNAL_LIBS_DIR}/ImGui")
set(UWU_IMGUIZMO_DIR "${UWU_EXTERNAL_LIBS_DIR}/ImGuizmo")
set(UWU_IMGUI_SOURCES
    "${UWU_IMGUI_DIR}/imgui.cpp"
    "${UWU_IMGUI_DIR}/imgui_draw.cpp"
    "${UWU_IMGUI_DIR}/imgui_tables.cpp"
    "${UWU_IMGUI_DIR}/imgui_widgets.cpp"
    "${UWU_IMGUI_DIR}/imgui_demo.cpp"
    "${UWU_IMGUI_DIR}/imgui_impl_win32.cpp"
    "${UWU_IMGUI_DIR}/imgui_impl_dx12.cpp"
)
set(UWU_IMGUIZMO_SOURCES
    "${UWU_IMGUIZMO_DIR}/ImGuizmo.cpp"
)

foreach(UWU_IMGUI_SOURCE ${UWU_IMGUI_SOURCES})
    if(NOT EXISTS "${UWU_IMGUI_SOURCE}")
        message(FATAL_ERROR "ImGui source not found: ${UWU_IMGUI_SOURCE}")
    endif()
endforeach()

foreach(UWU_IMGUIZMO_SOURCE ${UWU_IMGUIZMO_SOURCES})
    if(NOT EXISTS "${UWU_IMGUIZMO_SOURCE}")
        message(FATAL_ERROR "ImGuizmo source not found: ${UWU_IMGUIZMO_SOURCE}")
    endif()
endforeach()

target_sources(UwU_Engine PRIVATE ${UWU_IMGUI_SOURCES} ${UWU_IMGUIZMO_SOURCES})
target_include_directories(UwU_Engine PRIVATE "${UWU_IMGUI_DIR}" "${UWU_IMGUIZMO_DIR}")
source_group("ExternalLibs\\ImGui" FILES ${UWU_IMGUI_SOURCES})
source_group("ExternalLibs\\ImGuizmo" FILES ${UWU_IMGUIZMO_SOURCES})

set(UWU_GLM_INCLUDE_DIR "${UWU_EXTERNAL_LIBS_DIR}")
if(EXISTS "${UWU_GLM_INCLUDE_DIR}/glm/glm.hpp")
    target_include_directories(UwU_Engine PUBLIC "${UWU_GLM_INCLUDE_DIR}")
    target_compile_definitions(UwU_Engine PUBLIC
        GLM_FORCE_LEFT_HANDED
        GLM_FORCE_DEPTH_ZERO_TO_ONE
        GLM_FORCE_RADIANS
    )
    message(STATUS "GLM enabled from ${UWU_GLM_INCLUDE_DIR}/glm")
else()
    message(FATAL_ERROR "GLM headers not found in ${UWU_GLM_INCLUDE_DIR}/glm")
endif()

set(UWU_NLOHMANN_JSON_INCLUDE_DIR "${UWU_EXTERNAL_LIBS_DIR}/nlohmann_json/include")
if(EXISTS "${UWU_NLOHMANN_JSON_INCLUDE_DIR}/nlohmann/json.hpp")
    target_include_directories(UwU_Engine PRIVATE "${UWU_NLOHMANN_JSON_INCLUDE_DIR}")
    message(STATUS "nlohmann_json enabled from ${UWU_NLOHMANN_JSON_INCLUDE_DIR}")
else()
    message(FATAL_ERROR "nlohmann_json headers not found in ${UWU_NLOHMANN_JSON_INCLUDE_DIR}")
endif()

set(UWU_STB_IMAGE_DIR "${UWU_EXTERNAL_LIBS_DIR}/stb_image")
if(EXISTS "${UWU_STB_IMAGE_DIR}/stb_image.h")
    target_include_directories(UwU_Engine PRIVATE "${UWU_STB_IMAGE_DIR}")
    target_compile_definitions(UwU_Engine PRIVATE UWU_HAS_STB_IMAGE=1)
    message(STATUS "stb_image enabled from ${UWU_STB_IMAGE_DIR}")
else()
    message(STATUS "stb_image headers not found in ${UWU_STB_IMAGE_DIR}")
endif()

set(UWU_ASSIMP_ROOT "${UWU_EXTERNAL_LIBS_DIR}/Assimp")
set(UWU_ASSIMP_INCLUDE_DIR "${UWU_ASSIMP_ROOT}/include")
set(UWU_ASSIMP_DEBUG_LIB "${UWU_ASSIMP_ROOT}/lib/Debug/assimp-vc143-mtd.lib")
set(UWU_ASSIMP_DEBUG_DLL "${UWU_ASSIMP_ROOT}/bin/Debug/assimp-vc143-mtd.dll")
set(UWU_ASSIMP_RELEASE_LIB "${UWU_ASSIMP_ROOT}/lib/Release/assimp-vc143-mt.lib")
set(UWU_ASSIMP_RELEASE_DLL "${UWU_ASSIMP_ROOT}/bin/Release/assimp-vc143-mt.dll")
set(UWU_ASSIMP_DEBUG_ENABLED FALSE)
set(UWU_ASSIMP_RELEASE_ENABLED FALSE)

if(NOT EXISTS "${UWU_ASSIMP_INCLUDE_DIR}/assimp/Importer.hpp"
    OR NOT EXISTS "${UWU_ASSIMP_INCLUDE_DIR}/assimp/scene.h"
    OR NOT EXISTS "${UWU_ASSIMP_INCLUDE_DIR}/assimp/postprocess.h")
    message(FATAL_ERROR "Assimp headers not found in ${UWU_ASSIMP_INCLUDE_DIR}")
endif()

target_include_directories(UwU_Engine PRIVATE "${UWU_ASSIMP_INCLUDE_DIR}")

if(EXISTS "${UWU_ASSIMP_DEBUG_LIB}")
    target_link_libraries(UwU_Engine PRIVATE "$<$<CONFIG:Debug>:${UWU_ASSIMP_DEBUG_LIB}>")
    set(UWU_ASSIMP_DEBUG_ENABLED TRUE)
    message(STATUS "Assimp Debug lib enabled from ${UWU_ASSIMP_DEBUG_LIB}")
else()
    message(STATUS "Assimp Debug lib not found at ${UWU_ASSIMP_DEBUG_LIB}")
endif()

if(EXISTS "${UWU_ASSIMP_RELEASE_LIB}")
    target_link_libraries(UwU_Engine PRIVATE "$<$<NOT:$<CONFIG:Debug>>:${UWU_ASSIMP_RELEASE_LIB}>")
    set(UWU_ASSIMP_RELEASE_ENABLED TRUE)
    message(STATUS "Assimp Release lib enabled from ${UWU_ASSIMP_RELEASE_LIB}")
else()
    message(STATUS "Assimp Release lib not found at ${UWU_ASSIMP_RELEASE_LIB}")
endif()

if(NOT UWU_ASSIMP_DEBUG_ENABLED AND NOT UWU_ASSIMP_RELEASE_ENABLED)
    message(FATAL_ERROR "Assimp libraries not found in ${UWU_ASSIMP_ROOT}/lib")
endif()

target_precompile_headers(UwU_Engine PUBLIC
    "src/uwupch.h" 
)

# Create folder and copy DLL next to Sandbox.exe
add_custom_command(TARGET UwU_Engine POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${OUTPUT_DIR}/Sandbox
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:UwU_Engine>
        ${OUTPUT_DIR}/Sandbox/
    COMMENT "Copying UwU_Engine.dll to {OUTPUT_DIR}/Sandbox/"
)

if(UWU_ASSIMP_DEBUG_ENABLED AND EXISTS "${UWU_ASSIMP_DEBUG_DLL}")
    add_custom_command(TARGET UwU_Engine POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${UWU_ASSIMP_DEBUG_DLL}"
            "${OUTPUT_DIR}/Sandbox/"
        COMMENT "Copying Assimp Debug DLL to Sandbox output"
    )
endif()

if(UWU_ASSIMP_RELEASE_ENABLED AND EXISTS "${UWU_ASSIMP_RELEASE_DLL}")
    add_custom_command(TARGET UwU_Engine POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${UWU_ASSIMP_RELEASE_DLL}"
            "${OUTPUT_DIR}/Sandbox/"
        COMMENT "Copying Assimp Release DLL to Sandbox output"
    )
endif()
