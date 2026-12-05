cmake_minimum_required(VERSION 3.20)
project(CMSNGTool LANGUAGES CXX RC)

# CMS-NG（极域 v3.4.6178）反制工具箱
# 纯 Win32 + GDI+，无第三方运行时依赖；MinGW 与 MSVC 均可构建。

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(OUT_DIR ${CMAKE_BINARY_DIR}/out)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${OUT_DIR})

# ---------------------------------------------------------------- 内嵌 DLL
# 两个注入模块先编成 DLL，再由 Python 脚本转成 C++ 字节数组头文件，
# 最后打进 exe —— 交付物只有一个 exe，运行时自己释放。
find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(EMBED ${CMAKE_SOURCE_DIR}/work/embed.py)
set(GEN_DIR ${CMAKE_BINARY_DIR}/gen)
file(MAKE_DIRECTORY ${GEN_DIR})

add_library(cmsngshield SHARED src/shield_dll.cpp)
target_link_libraries(cmsngshield PRIVATE user32)
set_target_properties(cmsngshield PROPERTIES
    PREFIX "" OUTPUT_NAME "cmsngshield"
    RUNTIME_OUTPUT_DIRECTORY ${GEN_DIR}
    LINK_FLAGS "-static")

add_library(cmsngfake SHARED src/fake_dll.cpp)
target_link_libraries(cmsngfake PRIVATE gdi32 gdiplus user32 ole32)
set_target_properties(cmsngfake PROPERTIES
    PREFIX "" OUTPUT_NAME "cmsngfake"
    RUNTIME_OUTPUT_DIRECTORY ${GEN_DIR}
    LINK_FLAGS "-static")

set(SHIELD_H ${GEN_DIR}/shield_blob.h)
set(FAKE_H   ${GEN_DIR}/fake_blob.h)

add_custom_command(
    OUTPUT ${SHIELD_H}
    COMMAND ${Python3_EXECUTABLE} ${EMBED} $<TARGET_FILE:cmsngshield> ${SHIELD_H} ShieldDll
    DEPENDS cmsngshield ${EMBED}
    COMMENT "生成 shield_blob.h")

add_custom_command(
    OUTPUT ${FAKE_H}
    COMMAND ${Python3_EXECUTABLE} ${EMBED} $<TARGET_FILE:cmsngfake> ${FAKE_H} FakeDll
    DEPENDS cmsngfake ${EMBED}
    COMMENT "生成 fake_blob.h")

# ---------------------------------------------------------------- 主程序
add_executable(CMSNGTool WIN32
    src/main.cpp
    src/ops.cpp
    src/ops_screen.cpp
    src/ops_window.cpp
    ${SHIELD_H}
    ${FAKE_H}
)

# 生成的头文件在 build 目录里，需要把它加进搜索路径
target_include_directories(CMSNGTool PRIVATE ${GEN_DIR} ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(CMSNGTool PRIVATE
    gdiplus shlwapi psapi advapi32 shell32 ole32 uuid comdlg32 user32 gdi32)

if(MINGW)
    # -municode: 使用 wWinMain；-static: 不依赖 libstdc++/libgcc DLL
    target_link_options(CMSNGTool PRIVATE -municode -static)
    target_compile_options(CMSNGTool PRIVATE -O2 -municode)
    # blob 头文件体积大，关掉未使用变量告警
    target_compile_options(CMSNGTool PRIVATE -Wno-unused-variable -Wno-unused-function)
elseif(MSVC)
    target_compile_options(CMSNGTool PRIVATE /W3 /utf-8)
    target_link_options(CMSNGTool PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup)
endif()

# Win32 API 一律走宽字符版本：IDC_ARROW / IDI_APPLICATION 等宏才能展开成 LPCWSTR
# 注意：不能加 WIN32_LEAN_AND_MEAN —— GDI+ 头文件依赖它剔除的 oaidl/objidl（PROPID）
target_compile_definitions(CMSNGTool PRIVATE UNICODE _UNICODE NOMINMAX)
target_compile_definitions(cmsngshield PRIVATE UNICODE _UNICODE)
target_compile_definitions(cmsngfake PRIVATE UNICODE _UNICODE)

set_target_properties(CMSNGTool PROPERTIES OUTPUT_NAME "CMSNGTool")
