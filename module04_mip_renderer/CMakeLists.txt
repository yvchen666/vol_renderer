cmake_minimum_required(VERSION 3.20)
add_executable(module04_mip_renderer src/main.cpp)
target_include_directories(module04_mip_renderer PRIVATE include)
target_link_libraries(module04_mip_renderer PRIVATE vol_common imgui_lib)
add_custom_command(TARGET module04_mip_renderer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders
    $<TARGET_FILE_DIR:module04_mip_renderer>/shaders)
