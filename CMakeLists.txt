cmake_minimum_required(VERSION 3.16)
project(gamerecon VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# x86 target (original game is 32-bit)
if(FALSE)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m32")
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m32")
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -m32")
endif()

# Platform detection
if(WIN32)
    set(PLATFORM_WINDOWS TRUE)
    add_definitions(-DPLATFORM_WINDOWS -DWIN32_LEAN_AND_MEAN -DNOMINMAX)
elseif(APPLE)
    set(PLATFORM_MACOS TRUE)
    add_definitions(-DPLATFORM_MACOS)
else()
    set(PLATFORM_LINUX TRUE)
    add_definitions(-DPLATFORM_LINUX)
endif()

# Compiler settings
if(MSVC)
    add_compile_options(/W3 /Zc:__cplusplus /permissive- /utf-8)
    add_compile_options(/wd4068)  # unknown pragma
    add_compile_options(/wd4244)  # conversion warning
    add_compile_options(/wd4305)  # truncation warning
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
    add_compile_options(-fno-rtti -fno-exceptions)
endif()

# Source files
file(GLOB_RECURSE GAMERECON_SOURCES CONFIGURE_DEPENDS
    "*.cpp"
    "*.h"
)

# Never pull in files from a build directory.
#   注意：不能只用 ${CMAKE_BINARY_DIR} —— 源码树里可能同时存在 build/ 和
#   build-asan/（见 tools/build_asan.sh），非当前构建目录里的 CMake 探针
#   （build/CMakeFiles/3.28.3/CompilerIdCXX/CMakeCXXCompilerId.cpp）会被
#   GLOB 扫进来，链接时报 multiple definition of `main'。
list(FILTER GAMERECON_SOURCES EXCLUDE REGEX "${CMAKE_BINARY_DIR}/")
list(FILTER GAMERECON_SOURCES EXCLUDE REGEX "${CMAKE_SOURCE_DIR}/build[^/]*/")

# tools/ 下是独立的诊断/回归程序（各有自己的 main），不能编进 gamerecon。
list(FILTER GAMERECON_SOURCES EXCLUDE REGEX "${CMAKE_SOURCE_DIR}/tools/")

add_executable(gamerecon ${GAMERECON_SOURCES})

target_include_directories(gamerecon PRIVATE
    ${CMAKE_SOURCE_DIR}
)

# Platform-specific libraries
if(WIN32)
    target_link_libraries(gamerecon PRIVATE
        winmm ws2_32 ddraw dxguid dsound
        user32 gdi32 kernel32 advapi32 shell32 comctl32 version
    )
elseif(PLATFORM_LINUX)
    target_link_libraries(gamerecon PRIVATE
        pthread dl
    )
endif()

# ---------------------------------------------------------------------------
# SDL2 窗口后端（可选）
#
# ScreenOutput.cpp 里 SDL 分支整段受 OPENYR_HAVE_SDL2 保护：没有开发包时
# 只剩 BMP 导出。原版是 DirectDraw 全屏窗口 + WndProc 收输入；SDL 后端是
# 本工程的宿主替代，功能等价即可（同样的像素、同样的鼠标键盘语义）。
# 探测失败不是错误——只是没有窗口，headless 回归仍可跑。
# ---------------------------------------------------------------------------
# 交叉编译（MinGW → Windows）时绝不能查询宿主机的 pkg-config：它会把
# /usr/include/SDL2、/usr/lib/x86_64-linux-gnu 之类 Linux 头/库混进 Windows
# 目标，轻则头文件冲突（stdint.h → bits/libc-header-start.h 找不到），重则
# 链接出 Linux 依赖。Windows 目标在无 SDL2 时使用内置 GDI 呈现后端
# （Rendering/ScreenOutput.cpp），不依赖 SDL。
if(NOT CMAKE_CROSSCOMPILING)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SDL2 QUIET sdl2)
    endif()
endif()

if(SDL2_FOUND)
    message(STATUS "SDL2 found (${SDL2_VERSION}) — enabling window + input backend")
    target_compile_definitions(gamerecon PRIVATE OPENYR_HAVE_SDL2=1)
    target_include_directories(gamerecon PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(gamerecon PRIVATE ${SDL2_LIBRARIES})
    target_link_directories(gamerecon PRIVATE ${SDL2_LIBRARY_DIRS})
elseif(WIN32)
    message(STATUS "SDL2 not found — using native Win32 GDI presentation backend")
else()
    message(STATUS "SDL2 not found — window backend disabled (BMP dump only)")
endif()

# Output directory
set_target_properties(gamerecon PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)