cmake_minimum_required(VERSION 3.20)
project(LiuyTools VERSION 1.0.0 LANGUAGES C CXX)

# 默认使用 Release 构建（未指定 CMAKE_BUILD_TYPE 时）
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# 所有产物统一输出到 <build>/bin
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# 公共编译定义与警告选项
set(LIUYTOOLS_DEFS
    UNICODE
    _UNICODE
    WINVER=0x0601
    _WIN32_WINNT=0x0601
)
set(LIUYTOOLS_WARN_FLAGS -Wall -Wextra)

# Windows 系统库
set(LIUYTOOLS_WIN_LIBS
    user32
    gdi32
    shell32
    comdlg32
    advapi32
    ole32
    uuid
    dwrite
    d2d1
)

# ---------------- 主程序 ----------------
set(LIUYTOOLS_SOURCES
    main.c
    UI/MainWindow.c
    UI/TextRenderer.cpp
    UI/MenuItemDialog.c
    UI/SettingsWindow.c
    Util/AppPath.c
    Util/ConfigStore.c
    Util/DpiSupport.c
    Util/Logger.c
    Util/MenuStore.c
    Util/ShortcutResolver.c
    Util/SystemIntegration.c
    Util/ThemePalette.c
)

add_executable(LiuyTools WIN32 ${LIUYTOOLS_SOURCES})
target_include_directories(LiuyTools PRIVATE Util UI)
target_compile_definitions(LiuyTools PRIVATE ${LIUYTOOLS_DEFS})
target_compile_options(LiuyTools PRIVATE ${LIUYTOOLS_WARN_FLAGS})
target_link_libraries(LiuyTools PRIVATE ${LIUYTOOLS_WIN_LIBS})
# 静态链接 C 运行时，避免运行依赖外部 DLL
target_link_options(LiuyTools PRIVATE -static -static-libgcc -static-libstdc++)

# 将默认配置文件复制到可执行文件同目录（供首次运行使用）
foreach(cfg Config.ini Menu.ini)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/Config/${cfg})
        add_custom_command(TARGET LiuyTools POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:LiuyTools>/Config
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/Config/${cfg}
                $<TARGET_FILE_DIR:LiuyTools>/Config/${cfg}
        )
    endif()
endforeach()

# ---------------- 单元测试 ----------------
#[[
option(LIUYTOOLS_BUILD_TESTS "Build unit tests" ON)

if(LIUYTOOLS_BUILD_TESTS)
    enable_testing()

    add_executable(AuditTests
        Tests/AuditTests.c
        Util/ConfigStore.c
        Util/MenuStore.c
    )
    target_include_directories(AuditTests PRIVATE Util UI)
    target_compile_definitions(AuditTests PRIVATE ${LIUYTOOLS_DEFS})
    target_compile_options(AuditTests PRIVATE ${LIUYTOOLS_WARN_FLAGS})
    target_link_libraries(AuditTests PRIVATE ${LIUYTOOLS_WIN_LIBS})
    target_link_options(AuditTests PRIVATE -municode -static -static-libgcc)

    add_test(NAME AuditTests COMMAND AuditTests)
endif()
]]