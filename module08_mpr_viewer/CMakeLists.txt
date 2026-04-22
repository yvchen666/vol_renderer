cmake_minimum_required(VERSION 3.20)
project(module08_mpr_viewer CXX C)

add_executable(module08_mpr_viewer
    src/main.cpp
)

target_include_directories(module08_mpr_viewer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(module08_mpr_viewer PRIVATE
    vol_common
    imgui_lib
)

add_custom_command(TARGET module08_mpr_viewer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders
        $<TARGET_FILE_DIR:module08_mpr_viewer>/shaders
    COMMENT "Copying shaders for module08"
)
