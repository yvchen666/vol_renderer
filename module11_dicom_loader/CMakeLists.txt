cmake_minimum_required(VERSION 3.20)
project(module11_dicom_loader)

add_executable(module11_dicom_loader
    src/main.cpp
    src/dicom_loader.cpp
    src/shepp_logan.cpp
)

target_include_directories(module11_dicom_loader PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(module11_dicom_loader PRIVATE
    vol_common
    imgui_lib
)

file(GLOB SHADER_FILES "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*")
foreach(SHADER ${SHADER_FILES})
    get_filename_component(SHADER_NAME ${SHADER} NAME)
    configure_file(${SHADER} ${CMAKE_CURRENT_BINARY_DIR}/shaders/${SHADER_NAME} COPYONLY)
endforeach()
