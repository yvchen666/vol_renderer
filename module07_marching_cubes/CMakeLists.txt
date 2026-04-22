cmake_minimum_required(VERSION 3.20)
project(module07_marching_cubes CXX C)

add_executable(module07_marching_cubes
    src/main.cpp
    src/marching_cubes.cpp
)

target_include_directories(module07_marching_cubes PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(module07_marching_cubes PRIVATE
    vol_common
    imgui_lib
)

# Copy shaders to build directory
add_custom_command(TARGET module07_marching_cubes POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders
        $<TARGET_FILE_DIR:module07_marching_cubes>/shaders
    COMMENT "Copying shaders for module07"
)
