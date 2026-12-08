cmake_minimum_required(VERSION 3.16)
project(DataClonePro VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# 跨平台编译选项
if(WIN32)
    set(CMAKE_WIN32_EXECUTABLE ON)
    add_definitions(-DUNICODE -D_UNICODE)
endif()

if(APPLE)
    set(CMAKE_MACOSX_BUNDLE ON)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0")
    
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Build architectures for macOS (Universal Binary)" FORCE)
    endif()
    
    # 代码签名配置（可选，通过环境变量或CMake选项设置）
    # 使用示例: cmake -DAPPLE_DEVELOPER_ID="Developer ID Application: Your Name (TEAM_ID)" ..
    if(DEFINED APPLE_DEVELOPER_ID)
        set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "${APPLE_DEVELOPER_ID}")
        set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Manual")
        message(STATUS "Code signing enabled with identity: ${APPLE_DEVELOPER_ID}")
    else()
        # 禁用代码签名，方便本地测试
        set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Manual")
        set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "-")
        set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED NO)
    endif()
    
    # 启用强化运行时（Hardened Runtime）— 仅在有正式签名时启用
    if(DEFINED APPLE_DEVELOPER_ID)
        set(CMAKE_XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME YES)
    else()
        set(CMAKE_XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME NO)
    endif()
    
    # 设置Info.plist模板
    set(MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/src/resources/Info.plist.in)
    
    # 设置应用图标
    set(MACOSX_BUNDLE_ICON_FILE AppIcon.icns)
    
    message(STATUS "macOS deployment target: ${CMAKE_OSX_DEPLOYMENT_TARGET}")
    message(STATUS "Building Universal Binary for architectures: ${CMAKE_OSX_ARCHITECTURES}")
endif()

# MSVC 特定设置
if(MSVC)
    add_compile_options(/Zc:__cplusplus /permissive-)
    # 设置源文件和执行字符集为UTF-8，解决中文注释乱码问题
    add_compile_options(/utf-8)
    # 启用安全检查
    add_compile_options(/GS)  # 缓冲区安全检查
    add_compile_options(/sdl) # 安全开发生命周期检查
endif()

# GCC/Clang 安全编译选项
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-fstack-protector-strong)  # 栈保护
    # _FORTIFY_SOURCE 需要优化级别 >= 1 才能生效，仅在非 Debug 构建中启用
    add_compile_options($<$<NOT:$<CONFIG:Debug>>:-D_FORTIFY_SOURCE=2>)
endif()

# 查找 Qt6
find_package(Qt6 REQUIRED COMPONENTS Widgets Network Concurrent Sql LinguistTools PrintSupport SvgWidgets)

if(APPLE)
    set(OPENSSL_ROOT_DIR "${OPENSSL_ROOT_DIR}" CACHE PATH "OpenSSL root directory")
    if(NOT OPENSSL_ROOT_DIR)
        # Universal Binary build: use universal OpenSSL libraries
        if(CMAKE_OSX_ARCHITECTURES MATCHES "x86_64.*arm64|arm64.*x86_64")
            set(OPENSSL_UNIVERSAL_DIR "${CMAKE_SOURCE_DIR}/third_party/openssl-universal")
            if(EXISTS "${OPENSSL_UNIVERSAL_DIR}/lib/libcrypto.a")
                set(OPENSSL_ROOT_DIR "${OPENSSL_UNIVERSAL_DIR}")
            elseif(EXISTS /opt/homebrew/opt/openssl@3)
                set(OPENSSL_ROOT_DIR /opt/homebrew/opt/openssl@3)
            elseif(EXISTS /usr/local/opt/openssl@3)
                set(OPENSSL_ROOT_DIR /usr/local/opt/openssl@3)
            endif()
        else()
            if(EXISTS /opt/homebrew/opt/openssl@3)
                set(OPENSSL_ROOT_DIR /opt/homebrew/opt/openssl@3)
            elseif(EXISTS /usr/local/opt/openssl@3)
                set(OPENSSL_ROOT_DIR /usr/local/opt/openssl@3)
            endif()
        endif()
    endif()
    # For Universal Binary, force static linking of OpenSSL
    if(CMAKE_OSX_ARCHITECTURES MATCHES "x86_64.*arm64|arm64.*x86_64")
        set(OPENSSL_USE_STATIC_LIBS TRUE CACHE BOOL "Use static OpenSSL libs" FORCE)
    endif()
endif()

# Windows：优先使用仓库自带的 OpenSSL（third_party/openssl，x64 导入库）。
# 用户通过 OPENSSL_ROOT_DIR 指定了其他路径，或仓库中没有自带文件时，查找系统安装
if(WIN32 AND NOT OPENSSL_ROOT_DIR
   AND EXISTS "${CMAKE_SOURCE_DIR}/third_party/openssl/include/openssl/opensslv.h")
    set(OPENSSL_ROOT_DIR "${CMAKE_SOURCE_DIR}/third_party/openssl")
endif()
find_package(OpenSSL REQUIRED)

# xxHash 配置
option(USE_SYSTEM_XXHASH "Use system xxHash library" OFF)
if(USE_SYSTEM_XXHASH)
    find_package(xxHash REQUIRED)
else()
    # 使用内置 xxHash
    add_subdirectory(third_party/xxhash)
endif()

# BLAKE3 配置
add_subdirectory(third_party/blake3)

# SQLite3 配置
add_subdirectory(third_party/sqlite3)

# 测试构建选项（默认关闭，不影响主构建）
option(BUILD_TESTING "Build unit/integration/gui tests" OFF)

# 库源文件（不含 main.cpp，供主程序和测试共享）
set(LIB_SOURCES
    src/core/checksumcalculator.cpp
    src/core/checksumvalidator.cpp
    src/core/copyspeedcalculator.cpp
    src/core/filecopier.cpp
    src/core/task.cpp
    src/core/taskmanager.cpp
    src/core/reportgenerator.cpp
    src/core/diskspeedtester.cpp
    src/core/notificationservice.cpp
    src/core/databasemanager.cpp
    src/core/taskrepository.cpp
    src/core/shardmanager.cpp
    src/core/schemaversionmanager.cpp
    src/core/dctbexporter.cpp
    src/core/statisticsservice.cpp
    src/core/hardwarefingerprint.cpp
    src/core/securestorage.cpp
    src/models/datamodels.cpp
    src/ui/mainwindow.cpp
    src/ui/splashscreen.cpp
    src/ui/taskconfigpanel.cpp
    src/ui/tasklistpanel.cpp
    src/ui/logviewdialog.cpp
    src/ui/progressview.cpp
    src/ui/settingsdialog.cpp
    src/ui/diskspeedtestdialog.cpp
    src/ui/darkwindow.cpp
    src/ui/systeminfodialog.cpp
    src/ui/statisticsquerydialog.cpp
    src/ui/daterangewidget.cpp
    src/ui/dbmanagementdialog.cpp
    src/ui/animatedseparator.cpp
    src/ui/indicatordot.cpp
    src/ui/visibletabbar.cpp
    src/ui/visibletabwidget.cpp
    src/utils/diskutils.cpp
)

set(HEADERS
    src/core/checksumcalculator.h
    src/core/checksumvalidator.h
    src/core/copyspeedcalculator.h
    src/core/filecopier.h
    src/core/task.h
    src/core/taskmanager.h
    src/core/reportgenerator.h
    src/core/diskspeedtester.h
    src/core/notificationservice.h
    src/core/databasemanager.h
    src/core/taskrepository.h
    src/core/shardmanager.h
    src/core/schemaversionmanager.h
    src/core/dctbexporter.h
    src/core/statisticsservice.h
    src/core/hardwarefingerprint.h
    src/core/securestorage.h
    src/models/datamodels.h
    src/ui/mainwindow.h
    src/ui/splashscreen.h
    src/ui/taskconfigpanel.h
    src/ui/tasklistpanel.h
    src/ui/logviewdialog.h
    src/ui/progressview.h
    src/ui/settingsdialog.h
    src/ui/diskspeedtestdialog.h
    src/ui/systeminfodialog.h
    src/ui/statisticsquerydialog.h
    src/ui/dbmanagementdialog.h
    src/ui/daterangewidget.h
    src/ui/animatedseparator.h
    src/ui/indicatordot.h
    src/ui/visibletabbar.h
    src/ui/visibletabwidget.h
    src/ui/darkwindow.h
    src/ui/iconbutton.h
    src/ui/paginationutils.h
    src/models/dbmodels.h
    src/utils/diskutils.h
    src/utils/bufferutils.h
    src/utils/transactionguard.h
    src/utils/transactionguard.cpp
)

# macOS 平台特定源文件
if(APPLE)
    list(APPEND LIB_SOURCES
        src/platform/macos/macosdevicemonitor.mm
        src/platform/macos/macosterminatehandler.mm
    )
    list(APPEND HEADERS
        src/platform/macos/macosdevicemonitor.h
        src/platform/macos/macosterminatehandler.h
    )
endif()

# Windows 平台特定源文件
if(WIN32)
    list(APPEND LIB_SOURCES
        src/platform/windows/windowsdeviceinfo.cpp
    )
    list(APPEND HEADERS
        src/platform/windows/windowsdeviceinfo.h
    )
endif()



# Qt 资源文件
set(RESOURCES
    src/resources/resources.qrc
)

# 翻译文件
set(TS_FILES
    src/translations/dataclonepro_zh.ts
)

# 生成 .qm 文件
qt6_add_translation(QM_FILES ${TS_FILES})

# Windows 资源文件（图标）
if(WIN32)
    set(WIN_RESOURCES src/resources/app.rc)
endif()

# 创建核心静态库（主程序和测试共享）
add_library(DataCloneProLib STATIC ${LIB_SOURCES} ${HEADERS} ${RESOURCES} ${QM_FILES})

# 库链接依赖（PUBLIC 传递给依赖该库的 exe 和测试）
target_link_libraries(DataCloneProLib PUBLIC
    Qt6::Widgets
    Qt6::Network
    Qt6::Concurrent
    Qt6::Sql
    Qt6::PrintSupport
    Qt6::SvgWidgets
    OpenSSL::Crypto
)

# Windows 特定库
if(WIN32)
    target_link_libraries(DataCloneProLib PUBLIC
        Iphlpapi
        ws2_32
        Advapi32
        Secur32
    )
endif()

# macOS 特定框架
if(APPLE)
    target_link_libraries(DataCloneProLib PUBLIC
        "-framework IOKit"
        "-framework CoreFoundation"
        "-framework Security"
        "-framework Cocoa"
        "-framework Foundation"
        "-framework AppKit"
    )
endif()

if(USE_SYSTEM_XXHASH)
    target_link_libraries(DataCloneProLib PUBLIC xxHash::xxhash)
else()
    target_link_libraries(DataCloneProLib PUBLIC xxhash)
endif()

target_link_libraries(DataCloneProLib PUBLIC blake3)
target_link_libraries(DataCloneProLib PUBLIC sqlite3)

# Windows: diskspeedtester 启用异步异常处理，使 catch(...) 能捕获 SEH 异常（访问违规等）
if(WIN32 AND MSVC)
    set_source_files_properties(src/core/diskspeedtester.cpp PROPERTIES COMPILE_FLAGS "/EHa")
endif()

# 包含目录（PUBLIC 传递给依赖该库的 exe 和测试）
target_include_directories(DataCloneProLib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
    ${CMAKE_CURRENT_SOURCE_DIR}/src/models
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
    ${CMAKE_CURRENT_SOURCE_DIR}/src/utils
    ${CMAKE_CURRENT_SOURCE_DIR}/src/platform
)

# 创建可执行文件（仅 main.cpp + 资源）
add_executable(${PROJECT_NAME} src/main.cpp ${WIN_RESOURCES})
target_link_libraries(${PROJECT_NAME} PRIVATE DataCloneProLib)

if(APPLE)
    set_target_properties(${PROJECT_NAME} PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/src/resources/Info.plist.in"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.dataclonepro.DataClonePro"
        MACOSX_BUNDLE_BUNDLE_NAME "DataClonePro"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    )
    target_sources(${PROJECT_NAME} PRIVATE src/resources/icons/AppIcon.icns)
    set_source_files_properties(src/resources/icons/AppIcon.icns PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
endif()

# Windows: 嵌入 DPI 感知 manifest
if(WIN32 AND MSVC)
    target_sources(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/resources/app.manifest")
endif()

# 编译后复制翻译文件到输出目录
# MSVC 多配置构建: exe 输出到 ${CMAKE_BINARY_DIR}/<Config>/
# macOS App Bundle: applicationDirPath() 返回 <bundle>/Contents/MacOS/
if(APPLE)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/Debug/DataClonePro.app/Contents/Resources/translations"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/dataclonepro_zh.qm"
            "${CMAKE_BINARY_DIR}/Debug/DataClonePro.app/Contents/Resources/translations/dataclonepro_zh.qm"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/Release/DataClonePro.app/Contents/Resources/translations"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/dataclonepro_zh.qm"
            "${CMAKE_BINARY_DIR}/Release/DataClonePro.app/Contents/Resources/translations/dataclonepro_zh.qm"
        COMMENT "Copying translation files to macOS App Bundle Resources"
    )
else()
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/Debug/translations"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/dataclonepro_zh.qm"
            "${CMAKE_BINARY_DIR}/Debug/translations/dataclonepro_zh.qm"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/Release/translations"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/dataclonepro_zh.qm"
            "${CMAKE_BINARY_DIR}/Release/translations/dataclonepro_zh.qm"
        COMMENT "Copying translation files to Debug and Release translations directories"
    )
endif()

# 安装配置
install(TARGETS ${PROJECT_NAME}
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

# 测试子目录（仅在 BUILD_TESTING=ON 且 tests/ 存在时启用；开源发布版不含 tests/）
if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    enable_testing()
    add_subdirectory(tests)
elseif(BUILD_TESTING)
    message(STATUS "BUILD_TESTING is ON but tests/ is not present; tests will not be built")
endif()
