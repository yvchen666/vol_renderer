cmake_minimum_required(VERSION 3.20)
add_executable(module06_gradient_shading src/main.cpp)
target_include_directories(module06_gradient_shading PRIVATE include)
target_link_libraries(module06_gradient_shading PRIVATE vol_common imgui_lib)
add_custom_command(TARGET module06_gradient_shading POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders
    $<TARGET_FILE_DIR:module06_gradient_shading>/shaders)
