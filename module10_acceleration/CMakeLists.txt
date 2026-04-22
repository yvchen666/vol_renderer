cmake_minimum_required(VERSION 3.20)
project(module10_acceleration)

add_executable(module10_acceleration
    src/main.cpp
)

target_include_directories(module10_acceleration PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(module10_acceleration PRIVATE
    vol_common
    imgui_lib
)

# Copy shaders to build directory
file(GLOB SHADER_FILES "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*")
foreach(SHADER ${SHADER_FILES})
    get_filename_component(SHADER_NAME ${SHADER} NAME)
    configure_file(${SHADER} ${CMAKE_CURRENT_BINARY_DIR}/shaders/${SHADER_NAME} COPYONLY)
endforeach()
