cmake_minimum_required(VERSION 3.20)
project(nexus_core VERSION 0.1.0 LANGUAGES CXX)

# ============================================================================
# Настройки проекта
# ============================================================================
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# ============================================================================
# Опции сборки
# ============================================================================
option(NEXUS_CORE_BUILD_SHARED "Собрать как DLL" ON)
option(NEXUS_CORE_BUILD_EXAMPLE "Собрать пример (standalone exe)" OFF)
option(NEXUS_CORE_STUB_NETWORK "Использовать stub вместо SLikeNet" ON)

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
)

set(NEXUS_CORE_SOURCES
    src/NexusNet.cpp
    src/PacketProcessor.cpp
    src/DialogManager.cpp
)

set(STUB_SOURCES
    src/stub/RakPeerInterface_stub.cpp
)

# ============================================================================
# Платформенные библиотеки
# ============================================================================
if(WIN32)
    set(PLATFORM_LIBS ws2_32 winmm psapi)
else()
    set(PLATFORM_LIBS pthread)
endif()

# ============================================================================
# Stub библиотека (заменяет SLikeNet)
# ============================================================================
add_library(slikenet_stub STATIC ${STUB_SOURCES})
target_include_directories(slikenet_stub PUBLIC include)
target_compile_definitions(slikenet_stub PRIVATE RAKNET_NAMESPACE=nexus::stub)

# ============================================================================
# Основная библиотека
# ============================================================================
if(NEXUS_CORE_BUILD_SHARED)
    add_library(nexus_core SHARED
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_CORE_HEADERS}
        src/dllmain.cpp
    )
    
    target_include_directories(nexus_core PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    )
    
    target_compile_definitions(nexus_core PRIVATE
        NEXUS_CORE_EXPORTS
        _CRT_SECURE_NO_WARNINGS
    )
    
    target_link_libraries(nexus_core PRIVATE
        slikenet_stub
        ${PLATFORM_LIBS}
    )
    
    if(MSVC)
        target_compile_options(nexus_core PRIVATE /W4 /GR-)
        set_target_properties(nexus_core PROPERTIES PREFIX "" SUFFIX ".asi")
    else()
        target_compile_options(nexus_core PRIVATE -Wall -Wextra)
    endif()
    
    message(STATUS "Building nexus_core.asi")
else()
    add_library(nexus_core STATIC
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_CORE_HEADERS}
    )
    
    target_link_libraries(nexus_core PRIVATE slikenet_stub ${PLATFORM_LIBS})
    target_include_directories(nexus_core PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    )
    
    message(STATUS "Building nexus_core.lib")
endif()

# ============================================================================
# Пример (standalone executable)
# ============================================================================
if(NEXUS_CORE_BUILD_EXAMPLE)
    add_executable(nexus_core_example src/main.cpp)
    target_link_libraries(nexus_core_example PRIVATE nexus_core)
    target_compile_definitions(nexus_core_example PRIVATE NEXUS_CORE_STANDALONE_EXAMPLE)
endif()

message(STATUS "==============================================")
message(STATUS "SAMP-NEXUS CORE Configuration:")
message(STATUS "  Build type:    ${CMAKE_BUILD_TYPE}")
message(STATUS "  Library type:  ${NEXUS_CORE_BUILD_SHARED}")
message(STATUS "  C++ Standard:  ${CMAKE_CXX_STANDARD}")
message(STATUS "  Stub Network:  ${NEXUS_CORE_STUB_NETWORK}")
message(STATUS "==============================================")
