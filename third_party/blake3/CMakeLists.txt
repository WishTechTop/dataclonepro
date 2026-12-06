cmake_minimum_required(VERSION 3.16)
project(blake3 LANGUAGES C)

# Common sources compiled for all architectures
set(BLAKE3_COMMON_SOURCES
    blake3.c
    blake3_dispatch.c
    blake3_portable.c
)

# x86_64-specific sources (SSE2/SSE41/AVX2 intrinsics)
set(BLAKE3_X86_SOURCES
    blake3_sse2.c
    blake3_sse41.c
    blake3_avx2.c
)

# arm64-specific sources (NEON intrinsics)
set(BLAKE3_ARM_SOURCES
    blake3_neon.c
)

if(APPLE AND (CMAKE_OSX_ARCHITECTURES MATCHES "x86_64.*arm64|arm64.*x86_64" OR CMAKE_GENERATOR MATCHES "Xcode"))
    # Universal Binary build: build separate static libs per architecture and merge with lipo
    # 此方式同时适用于 Xcode 和 Makefile/Ninja 生成器

    # x86_64 static library
    set(BLAKE3_X86_ALL_SOURCES ${BLAKE3_COMMON_SOURCES} ${BLAKE3_X86_SOURCES})
    add_library(blake3_x86_64 STATIC ${BLAKE3_X86_ALL_SOURCES})
    target_compile_definitions(blake3_x86_64 PRIVATE BLAKE3_NO_AVX512)
    target_include_directories(blake3_x86_64 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(blake3_x86_64 PROPERTIES OSX_ARCHITECTURES "x86_64")
    set_source_files_properties(blake3_sse2.c PROPERTIES COMPILE_FLAGS "-msse2")
    set_source_files_properties(blake3_sse41.c PROPERTIES COMPILE_FLAGS "-msse4.1")
    set_source_files_properties(blake3_avx2.c PROPERTIES COMPILE_FLAGS "-mavx2")

    # arm64 static library
    set(BLAKE3_ARM_ALL_SOURCES ${BLAKE3_COMMON_SOURCES} ${BLAKE3_ARM_SOURCES})
    add_library(blake3_arm64 STATIC ${BLAKE3_ARM_ALL_SOURCES})
    target_compile_definitions(blake3_arm64 PRIVATE BLAKE3_NO_AVX512)
    target_include_directories(blake3_arm64 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(blake3_arm64 PROPERTIES OSX_ARCHITECTURES "arm64")

    # Merge with lipo to create universal static library
    set(BLAKE3_LIB_DIR ${CMAKE_CURRENT_BINARY_DIR})
    add_custom_command(
        OUTPUT ${BLAKE3_LIB_DIR}/libblake3.a
        COMMAND lipo -create
            $<TARGET_FILE:blake3_x86_64>
            $<TARGET_FILE:blake3_arm64>
            -output ${BLAKE3_LIB_DIR}/libblake3.a
        DEPENDS blake3_x86_64 blake3_arm64
        COMMENT "Creating universal blake3 static library with lipo"
    )
    add_custom_target(blake3_lipo ALL DEPENDS ${BLAKE3_LIB_DIR}/libblake3.a)

    # Create an INTERFACE library that links to the universal lib
    add_library(blake3 INTERFACE)
    target_include_directories(blake3 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(blake3 INTERFACE ${BLAKE3_LIB_DIR}/libblake3.a)
    add_dependencies(blake3 blake3_lipo)

else()
    # Single architecture build
    set(BLAKE3_SOURCES ${BLAKE3_COMMON_SOURCES})

    if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64|AMD64|i686|i386|x86")
        list(APPEND BLAKE3_SOURCES ${BLAKE3_X86_SOURCES})
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64|ARM64")
        list(APPEND BLAKE3_SOURCES ${BLAKE3_ARM_SOURCES})
    endif()

    # Also check CMAKE_OSX_ARCHITECTURES for single-arch Apple builds
    if(APPLE AND CMAKE_OSX_ARCHITECTURES)
        foreach(arch IN LISTS CMAKE_OSX_ARCHITECTURES)
            if(arch MATCHES "x86_64")
                list(APPEND BLAKE3_SOURCES ${BLAKE3_X86_SOURCES})
            elseif(arch MATCHES "arm64")
                list(APPEND BLAKE3_SOURCES ${BLAKE3_ARM_SOURCES})
            endif()
        endforeach()
        list(REMOVE_DUPLICATES BLAKE3_SOURCES)
    endif()

    add_library(blake3 STATIC ${BLAKE3_SOURCES})
    target_compile_definitions(blake3 PRIVATE BLAKE3_NO_AVX512)
    target_include_directories(blake3 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

    # Enable CPU feature flags for x86 intrinsics
    if(BLAKE3_SOURCES MATCHES "blake3_sse2")
        set_source_files_properties(blake3_sse2.c PROPERTIES COMPILE_FLAGS "-msse2")
    endif()
    if(BLAKE3_SOURCES MATCHES "blake3_sse41")
        set_source_files_properties(blake3_sse41.c PROPERTIES COMPILE_FLAGS "-msse4.1")
    endif()
    if(BLAKE3_SOURCES MATCHES "blake3_avx2")
        set_source_files_properties(blake3_avx2.c PROPERTIES COMPILE_FLAGS "-mavx2")
    endif()
endif()

if(MSVC)
    target_compile_options(blake3 PRIVATE $<$<CONFIG:Release>:/O2>)
    target_compile_options(blake3 PRIVATE $<$<CONFIG:MinSizeRel>:/O1>)
    target_compile_options(blake3 PRIVATE $<$<CONFIG:RelWithDebInfo>:/O2>)
else()
    if(NOT (APPLE AND (CMAKE_OSX_ARCHITECTURES MATCHES "x86_64.*arm64|arm64.*x86_64" OR CMAKE_GENERATOR MATCHES "Xcode")))
        target_compile_options(blake3 PRIVATE $<$<NOT:$<CONFIG:Debug>>:-O3>)
    endif()
endif()
