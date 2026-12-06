cmake_minimum_required(VERSION 3.16)
project(xxhash LANGUAGES C)

# xxHash 源文件 (单文件实现)
add_library(xxhash STATIC xxhash.c)

target_include_directories(xxhash PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# 编译优化 - 只在 Release 模式下启用优化
if(MSVC)
    # Debug 模式下不添加 /O2，避免与 /RTC1 冲突
    target_compile_options(xxhash PRIVATE $<$<CONFIG:Release>:/O2>)
    target_compile_options(xxhash PRIVATE $<$<CONFIG:MinSizeRel>:/O1>)
    target_compile_options(xxhash PRIVATE $<$<CONFIG:RelWithDebInfo>:/O2>)
else()
    target_compile_options(xxhash PRIVATE $<$<NOT:$<CONFIG:Debug>>:-O3>)
endif()
