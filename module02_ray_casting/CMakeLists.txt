cmake_minimum_required(VERSION 3.20)
add_executable(module02_ray_casting src/main.cpp)
target_include_directories(module02_ray_casting PRIVATE include)
target_link_libraries(module02_ray_casting PRIVATE vol_common imgui_lib)
add_custom_command(TARGET module02_ray_casting POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders
    $<TARGET_FILE_DIR:module02_ray_casting>/shaders)
