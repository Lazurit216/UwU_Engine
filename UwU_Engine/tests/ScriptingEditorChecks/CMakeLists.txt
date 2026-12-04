# Link the same engine objects as Sandbox. Only the test copies of the widget
# implementation and Lua's state manager need observation hooks.
add_library(ScriptingEditorCheckObjects STATIC $<TARGET_OBJECTS:UwU_Engine>)
set_target_properties(ScriptingEditorCheckObjects PROPERTIES FOLDER "Checks")
set(widgets "${CMAKE_SOURCE_DIR}/ExternalLibs/ImGui/imgui_widgets.cpp")
set(state_manager "${LUA_SRC}/lstate.c")
set_source_files_properties("${widgets}" PROPERTIES COMPILE_DEFINITIONS IMGUI_ENABLE_TEST_ENGINE)
set_source_files_properties("${state_manager}" PROPERTIES COMPILE_DEFINITIONS "LUA_USER_H=\"LuaStateHooks.h\"")

add_executable(ScriptingEditorChecks ScriptingEditorChecks.cpp "${widgets}" "${state_manager}")
target_compile_definitions(ScriptingEditorChecks PRIVATE UWU_PLATFORM_WINDOWS UWU_BUILD_DLL
    GLM_FORCE_LEFT_HANDED GLM_FORCE_DEPTH_ZERO_TO_ONE)
target_include_directories(ScriptingEditorChecks PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" $<TARGET_PROPERTY:UwU_Engine,INCLUDE_DIRECTORIES>)
get_target_property(engine_libraries UwU_Engine LINK_LIBRARIES)
target_link_libraries(ScriptingEditorChecks PRIVATE ScriptingEditorCheckObjects ${engine_libraries})
# The engine's post-build step stages the matching Assimp DLL next to the executable.
add_dependencies(ScriptingEditorChecks UwU_Engine)
set_target_properties(ScriptingEditorChecks PROPERTIES FOLDER "Checks" RUNTIME_OUTPUT_DIRECTORY "${OUTPUT_DIR}/Sandbox")
