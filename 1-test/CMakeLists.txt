cmake_minimum_required(VERSION 3.16)
project(ImGuiView LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 可执行文件输出到 bin/（含多配置生成器：强制各配置都落到同一 bin，不带 Debug/Release 子目录）
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/bin")
foreach(cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${cfg} "${CMAKE_CURRENT_SOURCE_DIR}/bin")
endforeach()

if(MSVC)
    add_compile_options(/utf-8)
    add_link_options(/IGNORE:4099)
endif()

# ============================================================
# 第三方根目录（你的 include/ 和 lib/ 在上一级）
# ============================================================
set(THIRD_PARTY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(THIRD_PARTY_INC ${THIRD_PARTY_DIR}/include)   # GLFW / glad / glm / KHR
set(THIRD_PARTY_LIB ${THIRD_PARTY_DIR}/lib)       # glfw3.lib / OpenGL32.Lib

# OpenGL（系统库）
find_package(OpenGL REQUIRED)

#分三个模块，imgui、glfw、主程序，imgui依赖glfw和OpenGL，主程序依赖imgui。

#glfw库
# 预编译的 GLFW：直接用 ../lib/glfw3.lib + ../include/GLFW
add_library(glfw STATIC IMPORTED)   # 创建一个名为 "glfw" 的对象
set_target_properties(glfw PROPERTIES
    IMPORTED_LOCATION ${THIRD_PARTY_LIB}/glfw3.lib      # 对象属性1：我的实体文件在这
    INTERFACE_INCLUDE_DIRECTORIES ${THIRD_PARTY_INC}    # 对象属性2：谁用我，就去这找头文件
)

# ImGui 源码（仓库在 ../imgui）
set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../imgui)

add_library(imgui STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/imgui_demo.cpp                 # 可选，调试用
    # 后端：GLFW + OpenGL3
    ${IMGUI_DIR}/backends/imgui_impl_glfw.cpp
    ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
)

target_include_directories(imgui PUBLIC
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
)

#CMake 会自动做两件极其聪明的事：
#把 glfw3.lib 的路径传给链接器（Linker）。
#自动把 ${THIRD_PARTY_INC} 添加到 imgui 的编译包含路径中（因为 INTERFACE 前缀的意思就是“接口，用来传给依赖者”）。
#所以不用多处设置，imgui 的使用者只要链接 imgui，就能自动获得 glfw3.lib 和 OpenGL32.lib 的链接信息，以及 GLFW 的头文件路径。
target_link_libraries(imgui PUBLIC
    glfw
    OpenGL::GL
)

#opencv
set(OPENCV_DIR "E:\\opencv\\build")
set(OPENCV_LIB_DIR "${OPENCV_DIR}/x64/vc16/lib")

add_library(opencv INTERFACE)

target_include_directories(opencv INTERFACE
    ${OPENCV_DIR}/include
)

target_link_libraries(opencv INTERFACE
    $<$<CONFIG:Debug>:${OPENCV_LIB_DIR}/opencv_world440d.lib>
    $<$<CONFIG:Debug>:${OPENCV_LIB_DIR}/opencv_img_hash440d.lib>
    $<$<NOT:$<CONFIG:Debug>>:${OPENCV_LIB_DIR}/opencv_world440.lib>
    $<$<NOT:$<CONFIG:Debug>>:${OPENCV_LIB_DIR}/opencv_img_hash440.lib>
)

# toupcam 相机 SDK（头文件/导入库放在上一级，与 GLFW 等一致；
# 运行期 toupcam.dll 已和 opencv 等 dll 一同常驻 bin/，无需构建期拷贝）
#   ../include/toupcam.h
#   ../lib/toupcam.lib
set(TOUPCAM_INC ${THIRD_PARTY_INC})
set(TOUPCAM_LIB ${THIRD_PARTY_LIB}/toupcam.lib)

add_library(toupcam INTERFACE)
target_include_directories(toupcam INTERFACE ${TOUPCAM_INC})
target_link_libraries(toupcam INTERFACE ${TOUPCAM_LIB})

#主程序
add_executable(${PROJECT_NAME}
    src/main.cpp
    src/App.cpp
    src/ui/MainWindow.cpp
    src/device/Camera.cpp
    src/processing/ImageProcessor.cpp
)

target_include_directories(${PROJECT_NAME} PRIVATE
    src
    src/ui
    src/device
    src/processing
    ${THIRD_PARTY_INC}                            # GLFW / glad / glm / KHR
)

#为什么没有链接glfw和OpenGL库？因为imgui库已经链接了它们，所以在这里不需要再次链接。
target_link_libraries(${PROJECT_NAME} PRIVATE
    imgui
    opencv
    toupcam
)