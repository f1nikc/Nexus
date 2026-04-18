# SAMP-NEXUS CORE — Hybrid Client Network Engine

## Структура проекта

```
samp-nexus-core/
├── include/
│   ├── nexus/
│   │   ├── core/
│   │   │   ├── NexusNet.h          # Главный класс сетевого ядра
│   │   │   ├── PacketQueue.h       # Потокобезопасная очередь пакетов
│   │   │   ├── PacketProcessor.h   # Обработчик пакетов
│   │   │   └── Types.h             # Общие типы данных
│   │   └── config.h                # Конфигурация сборки
├── src/
│   ├── NexusNet.cpp                # Реализация сетевого ядра
│   ├── PacketProcessor.cpp         # Реализация обработчика пакетов
│   └── main.cpp                    # Точка входа (пример использования)
├── CMakeLists.txt                  # Система сборки
├── vcpkg.json                      # Зависимости (SLikeNet)
└── README.md
```

## Интеграция с open.mp

Сетевое ядро NexusNet проектируется как **отдельная библиотека** (static или shared), которая может быть интегрирована в клиент open.mp следующими способами:

### Вариант 1: Static Library (Рекомендуется)
```
open.mp-client/
├── src/
│   └── net/
│       └── nexus_core/           # Подмодуль
│           ├── include/nexus/    # -> symlink -> ../../../samp-nexus-core/include/nexus/
│           └── src/              # -> symlink -> ../../../samp-nexus-core/src/
```

### Вариант 2: Submodule + CMake FetchContent
```cmake
FetchContent_Declare(
    nexus_core
    GIT_REPOSITORY https://github.com/your-org/samp-nexus-core.git
    GIT_TAG main
)
FetchContent_MakeAvailable(nexus_core)
target_link_libraries(omp-client PRIVATE nexus_core)
```

### Вариант 3: DLL Plugin
Собрать как `nexus_core.dll` и загружать через ASI-loader.

## Зависимости
- **SLikeNet** — форк RakNet (сетевой движок)
- **C++20** — для std::jthread, concepts, ranges
- **CMake 3.20+**

## Сборка
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```
