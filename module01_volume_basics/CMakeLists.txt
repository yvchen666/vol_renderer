cmake_minimum_required(VERSION 3.20)
add_executable(module01_volume_basics src/main.cpp)
target_include_directories(module01_volume_basics PRIVATE include)
target_link_libraries(module01_volume_basics PRIVATE vol_common imgui_lib)
add_custom_command(TARGET module01_volume_basics POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders
    $<TARGET_FILE_DIR:module01_volume_basics>/shaders)
