cmake_minimum_required(VERSION 3.20)
project(module09_tf_editor CXX C)

add_executable(module09_tf_editor
    src/main.cpp
    src/tf_editor.cpp
)

target_include_directories(module09_tf_editor PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(module09_tf_editor PRIVATE
    vol_common
    imgui_lib
)

add_custom_command(TARGET module09_tf_editor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders
        $<TARGET_FILE_DIR:module09_tf_editor>/shaders
    COMMENT "Copying shaders for module09"
)
