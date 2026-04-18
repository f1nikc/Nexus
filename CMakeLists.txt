cmake_minimum_required(VERSION 3.20)
project(nexus_core VERSION 0.1.0 LANGUAGES CXX)

# ============================================================================
# Настройки проекта
# ============================================================================

# Требуем C++20 (для std::jthread, concepts, ranges)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Позиционно-независимый код (для DLL)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# ============================================================================
# Опции сборки
# ============================================================================

option(NEXUS_CORE_BUILD_SHARED  "Собрать как DLL (ASI/DLL)" ON)
option(NEXUS_CORE_BUILD_EXAMPLE "Собрать пример (standalone exe)" OFF)
option(NEXUS_CORE_USE_VCPKG     "Использовать vcpkg для зависимостей" OFF)

# ============================================================================
# Зависимости: FetchContent (рекомендуемый способ)
# ============================================================================

include(FetchContent)

# ---------------------------------------------------------------------------
# 1. MinHook — библиотека для перехвата функций
# ---------------------------------------------------------------------------
message(STATUS "Fetching MinHook...")
FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG        1.3.3
)
FetchContent_MakeAvailable(minhook)

# MinHook создаёт target libminhook
# Для Windows нужно подключить библиотеку
if(WIN32)
    # MinHook под Windows использует libbase64 или встроенный энкодер
    target_compile_definitions(libminhook PRIVATE WIN32_LEAN_AND_MEAN)
endif()

# ---------------------------------------------------------------------------
# 2. ImGui — immediate mode GUI (с DirectX 9 и Win32 backend)
# ---------------------------------------------------------------------------
message(STATUS "Fetching ImGui...")
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        docking  # docking branch с поддержкой docking
)
FetchContent_MakeAvailable(imgui)

# ImGui не имеет CMakeLists.txt — создаём target вручную
add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx9.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
)

target_include_directories(imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)

# Подключаем DirectX 9 SDK (встроенный в Windows SDK)
target_link_libraries(imgui PRIVATE d3d9)

# Дефайн для компиляции
target_compile_definitions(imgui PRIVATE
    IMGUI_DISABLE_OBSOLETE_FUNCTIONS=1
)

# ---------------------------------------------------------------------------
# 3. SLikeNet — форк RakNet (сетевой движок)
# ---------------------------------------------------------------------------
# ВАРИАНТ A: Использовать FetchContent (если SLikeNet доступен на GitHub)
# ВАРИАНТ B: Использовать vcpkg (рекомендуется для production)

if(NEXUS_CORE_USE_VCPKG)
    # vcpkg: vcpkg install slikenet
    find_package(SLikeNet REQUIRED)
    message(STATUS "Using SLikeNet from vcpkg")
else()
    # FetchContent — клонируем репозиторий
    message(STATUS "Fetching SLikeNet...")
    FetchContent_Declare(
        slikenet
        GIT_REPOSITORY https://github.com/SLikeSoft/SLikeNet.git
        GIT_TAG        master
    )
    
    # SLikeNet имеет свой CMakeLists.txt но может требовать настройки
    # Если FetchContent не работает — используйте vcpkg (см. BUILD.md)
    # FetchContent_MakeAvailable(slikenet)
    
    # ЗАГЛУШКА: Пока SLikeNet не подключён, используем stub
    # УДАЛИТЬ этот блок когда SLikeNet будет доступен
    add_library(slikenet INTERFACE)
    message(WARNING "SLikeNet stub used — see BUILD.md for real SLikeNet setup")
endif()

# ============================================================================
# Платформенные библиотеки
# ============================================================================

if(WIN32)
    set(PLATFORM_LIBS
        ws2_32          # Winsock (для сетевого стека)
        winmm           # Multimedia timers
        d3d9            # DirectX 9 (для ImGui overlay)
        psapi           # Process status API (для vtable protection)
    )
else()
    set(PLATFORM_LIBS pthread)
endif()

# ============================================================================
# Исходные файлы
# ============================================================================

set(NEXUS_CORE_HEADERS
    include/nexus/core/Types.h
    include/nexus/core/PacketQueue.h
    include/nexus/core/PacketProcessor.h
    include/nexus/core/NexusNet.h
    include/nexus/core/DialogTypes.h
    include/nexus/core/DialogManager.h
    include/nexus/core/OverlayTypes.h
    include/nexus/core/OverlayManager.h
    include/nexus/core/PluginManager.h
)

set(NEXUS_CORE_SOURCES
    src/NexusNet.cpp
    src/PacketProcessor.cpp
    src/DialogManager.cpp
    src/OverlayManager.cpp
    src/PluginManager.cpp
)

# ============================================================================
# Цели сборки
# ============================================================================

# ---------------------------------------------------------------------------
# DLL (ASI/DLL для инъекции в gta_sa.exe)
# ---------------------------------------------------------------------------
if(NEXUS_CORE_BUILD_SHARED)
    add_library(nexus_core SHARED
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_CORE_HEADERS}
        src/dllmain.cpp
    )
    
    # Экспорт символов
    target_compile_definitions(nexus_core PRIVATE
        NEXUS_CORE_EXPORTS
        WIN32_LEAN_AND_MEAN
        _CRT_SECURE_NO_WARNINGS
    )
    
    # Линкуем зависимости
    target_link_libraries(nexus_core
        PRIVATE
            libminhook
            imgui
            slikenet
            ${PLATFORM_LIBS}
    )
    
    # Include directories
    target_include_directories(nexus_core
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    
    # Компиляция warnings
    target_compile_options(nexus_core PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/W4>
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic>
    )
    
    # MSVC-specific настройки
    if(MSVC)
        # Отключаем RTTI для уменьшения размера DLL
        target_compile_options(nexus_core PRIVATE /GR-)
        
        # Отключаем exceptions (опционально — если не используются throw/catch)
        # target_compile_options(nexus_core PRIVATE /EHs-c-)
        
        # Компилируем как DLL
        set_target_properties(nexus_core PROPERTIES
            OUTPUT_NAME "nexus_core"
            PREFIX ""          # Без "lib" префикса
            SUFFIX ".asi"      # ASI расширение (по сути DLL)
        )
    endif()
    
    # Копируем DLL в директорию GTA:SA после сборки (опционально)
    # set(GTA_SA_DIR "C:/Games/GTA San Andreas")
    # add_custom_command(TARGET nexus_core POST_BUILD
    #     COMMAND ${CMAKE_COMMAND} -E copy
    #         $<TARGET_FILE:nexus_core>
    #         "${GTA_SA_DIR}/nexus_core.asi"
    # )
    
    message(STATUS "Building nexus_core.asi (DLL for injection)")
    
# ---------------------------------------------------------------------------
# Static Library (для интеграции в open.mp client)
# ---------------------------------------------------------------------------
else()
    add_library(nexus_core STATIC
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_CORE_HEADERS}
    )
    
    target_link_libraries(nexus_core
        PRIVATE
            libminhook
            imgui
            slikenet
            ${PLATFORM_LIBS}
    )
    
    target_include_directories(nexus_core
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    
    message(STATUS "Building nexus_core.lib (static library)")
endif()

# ---------------------------------------------------------------------------
# Пример (standalone executable для тестирования)
# ---------------------------------------------------------------------------
if(NEXUS_CORE_BUILD_EXAMPLE)
    add_executable(nexus_core_example src/main.cpp)
    target_link_libraries(nexus_core_example PRIVATE nexus_core)
    target_compile_definitions(nexus_core_example PRIVATE
        NEXUS_CORE_STANDALONE_EXAMPLE
    )
endif()

# ============================================================================
# Установка
# ============================================================================

include(GNUInstallDirs)

install(
    TARGETS nexus_core
    EXPORT nexus_core-targets
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(
    DIRECTORY include/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

# ============================================================================
# Информация
# ============================================================================

message(STATUS "===============================================")
message(STATUS "SAMP-NEXUS CORE Configuration:")
message(STATUS "  Build type:      ${CMAKE_BUILD_TYPE}")
message(STATUS "  Library type:    ${NEXUS_CORE_BUILD_SHARED}")
message(STATUS "  C++ Standard:    ${CMAKE_CXX_STANDARD}")
message(STATUS "  Use vcpkg:       ${NEXUS_CORE_USE_VCPKG}")
message(STATUS "  Build example:   ${NEXUS_CORE_BUILD_EXAMPLE}")
message(STATUS "===============================================")
message(STATUS "")
message(STATUS "Dependencies:")
message(STATUS "  MinHook:         Fetched from GitHub")
message(STATUS "  ImGui:           Fetched from GitHub (docking branch)")
message(STATUS "  SLikeNet:        ${NEXUS_CORE_USE_VCPKG} ? 'vcpkg' : 'stub (see BUILD.md)'")
message(STATUS "===============================================")
