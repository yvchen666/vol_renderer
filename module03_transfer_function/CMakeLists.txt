cmake_minimum_required(VERSION 3.20)
add_executable(module03_transfer_function src/main.cpp)
target_include_directories(module03_transfer_function PRIVATE include)
target_link_libraries(module03_transfer_function PRIVATE vol_common imgui_lib)
add_custom_command(TARGET module03_transfer_function POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders
    $<TARGET_FILE_DIR:module03_transfer_function>/shaders)
