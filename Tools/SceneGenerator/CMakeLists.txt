cmake_minimum_required(VERSION 3.20)
project(SceneGenerator LANGUAGES CXX)

add_executable(SceneGenerator SceneGenerator.cpp)
target_compile_features(SceneGenerator PRIVATE cxx_std_20)
target_include_directories(SceneGenerator PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../ExternalLibs/nlohmann_json/include"
)
