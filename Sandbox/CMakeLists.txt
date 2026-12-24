project(Sandbox)

file(GLOB_RECURSE SANDBOX_SOURCES
	"${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

file(GLOB_RECURSE SANDBOX_SHADERS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hlsl")
foreach(SHADER ${SANDBOX_SHADERS})
    set_source_files_properties(${SHADER} PROPERTIES
        VS_TOOL_OVERRIDE "None"
    )
endforeach()
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX "Shaders" FILES ${SANDBOX_SHADERS})

file(GLOB SANDBOX_JSON "${CMAKE_CURRENT_SOURCE_DIR}/src/*.json")
foreach(JSON ${SANDBOX_JSON})
    set_source_files_properties(${JSON} PROPERTIES
        VS_TOOL_OVERRIDE "None"
    )
endforeach()
source_group("Config" FILES ${SANDBOX_JSON})

file(GLOB_RECURSE SANDBOX_ASSETS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Assets/*"
)
foreach(ASSET ${SANDBOX_ASSETS})
    set_source_files_properties(${ASSET} PROPERTIES
        HEADER_FILE_ONLY TRUE
        VS_TOOL_OVERRIDE "None"
    )
endforeach()
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src/Assets" PREFIX "Assets" FILES ${SANDBOX_ASSETS})

add_executable(Sandbox src/Sandbox.manifest src/Sandbox.rc ${SANDBOX_SOURCES} ${SANDBOX_SHADERS} ${SANDBOX_JSON} ${SANDBOX_ASSETS})

set_target_properties(Sandbox PROPERTIES
    OUTPUT_NAME "UwU Engine"
    FOLDER "Sandbox"
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/src"
    RUNTIME_OUTPUT_DIRECTORY   "${OUTPUT_DIR}/Sandbox"
    PDB_OUTPUT_DIRECTORY       "${INT_DIR}/Sandbox"
    COMPILE_PDB_OUTPUT_DIRECTORY "${INT_DIR}/Sandbox"
)

foreach(SOURCE_FILE ${SANDBOX_SOURCES})
    file(RELATIVE_PATH REL_PATH ${CMAKE_CURRENT_SOURCE_DIR}/src ${SOURCE_FILE})
    get_filename_component(SOURCE_DIR ${REL_PATH} DIRECTORY)
    
    if(SOURCE_DIR)
        source_group("src\\${SOURCE_DIR}" FILES ${SOURCE_FILE})
    else()
        source_group("src" FILES ${SOURCE_FILE})
    endif()
endforeach()

target_include_directories(Sandbox PRIVATE
    "${CMAKE_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/UwU_Engine/src"
    "${CMAKE_SOURCE_DIR}/ExternalLibs/nlohmann_json/include")
target_link_libraries(Sandbox PRIVATE UwU_Engine)
target_compile_definitions(Sandbox PRIVATE UWU_PLATFORM_WINDOWS)

# The scene generator and editor can change assets without causing a relink.
add_custom_target(SandboxAssets
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "${OUTPUT_DIR}/Sandbox/Assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Assets"
        "${OUTPUT_DIR}/Sandbox/Assets"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/src/engine_config.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/controls_config.json"
        "${OUTPUT_DIR}/Sandbox/"
    COMMENT "Updating Sandbox assets and configuration"
    VERBATIM
)
set_target_properties(SandboxAssets PROPERTIES FOLDER "Sandbox")
set(RENDERDOC_DLL "${CMAKE_SOURCE_DIR}/ExternalLibs/RenderDoc/renderdoc.dll")
if(EXISTS "${RENDERDOC_DLL}")
    add_custom_command(TARGET SandboxAssets POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${RENDERDOC_DLL}" "${OUTPUT_DIR}/Sandbox/"
        VERBATIM)
endif()
add_dependencies(Sandbox SandboxAssets)
