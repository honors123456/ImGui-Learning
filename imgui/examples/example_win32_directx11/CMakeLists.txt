cmake_minimum_required(VERSION 3.15)
project(example_win32_directx11)

# Collect all imgui source files
file(GLOB IMGUI_SOURCES
    "${CMAKE_SOURCE_DIR}/../../imgui.cpp"
    "${CMAKE_SOURCE_DIR}/../../imgui_demo.cpp"
    "${CMAKE_SOURCE_DIR}/../../imgui_draw.cpp"
    "${CMAKE_SOURCE_DIR}/../../imgui_tables.cpp"
    "${CMAKE_SOURCE_DIR}/../../imgui_widgets.cpp"
    "${CMAKE_SOURCE_DIR}/../../backends/imgui_impl_win32.cpp"
    "${CMAKE_SOURCE_DIR}/../../backends/imgui_impl_dx11.cpp"
    "${CMAKE_SOURCE_DIR}/main.cpp"
)

add_executable(${PROJECT_NAME} ${IMGUI_SOURCES})

target_include_directories(${PROJECT_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/../.."
    "${CMAKE_SOURCE_DIR}/../../backends"
)

target_compile_definitions(${PROJECT_NAME} PRIVATE UNICODE _UNICODE)

target_link_libraries(${PROJECT_NAME} PRIVATE
    d3d11.lib
    d3dcompiler.lib
    dxgi.lib
)
