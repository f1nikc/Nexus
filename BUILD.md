# ИНСТРУКЦИЯ ПО СБОРКЕ SAMP-NEXUS CORE

## Требования

- **Операционная система:** Windows 10/11 (x64)
- **Компилятор:** MSVC (Visual Studio 2022+) или Clang-cl
- **CMake:** 3.20 или выше
- **Git:** для FetchContent зависимостей
- **DirectX 9 SDK:** встроен в Windows SDK (не нужно устанавливать отдельно)

---

## Способ 1: CMake + Visual Studio (Рекомендуется)

### Шаг 1: Установка Visual Studio

1. Скачайте [Visual Studio 2022 Community](https://visualstudio.microsoft.com/)
2. При установке выберите workload: **"Разработка классических приложений на C++"**
3. Убедитесь что установлены компоненты:
   - MSVC v143 — VS 2022 C++ x64/x86
   - Windows 10/11 SDK
   - CMake tools for Windows

### Шаг 2: Клонирование репозитория

```bash
cd C:\nexus
git clone https://github.com/your-org/samp-nexus-core.git
cd samp-nexus-core
```

### Шаг 3: Генерация проекта CMake

Откройте **Developer Command Prompt for VS 2022** и выполните:

```bash
# Создаём директорию сборки
cmake -B build ^
    -DCMAKE_BUILD_TYPE=Release ^
    -DNEXUS_CORE_BUILD_SHARED=ON ^
    -DNEXUS_CORE_BUILD_EXAMPLE=OFF ^
    -DCMAKE_GENERATOR="Visual Studio 17 2022" ^
    -DCMAKE_GENERATOR_PLATFORM=x64
```

**Опции:**
| Опция | Значение | Описание |
|-------|----------|----------|
| `NEXUS_CORE_BUILD_SHARED` | ON | Собрать как `.asi` DLL для инъекции |
| `NEXUS_CORE_BUILD_SHARED` | OFF | Собрать как `.lib` static library |
| `NEXUS_CORE_BUILD_EXAMPLE` | ON | Собрать standalone example.exe |
| `NEXUS_CORE_USE_VCPKG` | ON | Использовать vcpkg для SLikeNet |

### Шаг 4: Сборка

```bash
cmake --build build --config Release
```

**Результат:** `build\src\Release\nexus_core.asi`

### Шаг 5: Установка в GTA:SA

Скопируйте `nexus_core.asi` в директорию GTA:SA:

```bash
copy build\src\Release\nexus_core.asi "C:\Games\GTA San Andreas\"
```

Или используйте ASI Loader (Ultimate ASI Loader):
```bash
copy build\src\Release\nexus_core.asi "C:\Games\GTA San Andreas\scripts\"
```

### Шаг 6: Запуск

1. Запустите `gta_sa.exe`
2. ASI Loader автоматически загрузит `nexus_core.asi`
3. Через 3 секунды инициализация завершится
4. Нажмите **F4** для отображения ImGui overlay
5. Проверьте `nexus_core.log` для логов

---

## Способ 2: CMake + vcpkg (для Production)

### Шаг 1: Установка vcpkg

```bash
cd C:\
git clone https://github.com/microsoft/vcpkg.git
cd vcpkg
.\bootstrap-vcpkg.bat
.\vcpkg integrate install
```

### Шаг 2: Установка зависимостей

```bash
.\vcpkg install slikenet:x64-windows
```

> **Примечание:** MinHook и ImGui НЕ через vcpkg — они подключаются через FetchContent.
> SLikeNet может не быть в vcpkg — в этом случае клонируйте вручную:
> ```bash
> .\vcpkg install --head slikenet:x64-windows
> ```

### Шаг 3: Генерация с vcpkg toolchain

```bash
cmake -B build ^
    -DCMAKE_BUILD_TYPE=Release ^
    -DNEXUS_CORE_USE_VCPKG=ON ^
    -DCMAKE_TOOLCHAIN_FILE=C:\vcpkg\scripts\buildsystems\vcpkg.cmake ^
    -DCMAKE_GENERATOR="Visual Studio 17 2022"
```

### Шаг 4: Сборка

```bash
cmake --build build --config Release
```

---

## Способ 3: Ручная сборка SLikeNet (если FetchContent не работает)

Если SLikeNet недоступен через FetchContent или vcpkg:

### Шаг 1: Клонировать SLikeNet

```bash
cd C:\nexus\samp-nexus-core
git clone https://github.com/SLikeSoft/SLikeNet.git extern/SLikeNet
```

### Шаг 2: Скомпилировать SLikeNet

```bash
cd extern/SLikeNet
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

### Шаг 3: Указать путь в CMake

```bash
cmake -B build ^
    -DCMAKE_BUILD_TYPE=Release ^
    -DSLikeNet_DIR=C:\nexus\samp-nexus-core\extern\SLikeNet\build ^
    -DNEXUS_CORE_USE_VCPKG=OFF
```

---

## Структура зависимостей

```
┌─────────────────────────────────────────────────────────────┐
│                    nexus_core.asi                             │
│                                                               │
│  ┌──────────────┐  ┌──────────────┐  ┌───────────────────┐  │
│  │  MinHook     │  │   ImGui      │  │    SLikeNet       │  │
│  │  (Fetch)     │  │  (Fetch)     │  │   (vcpkg/manual)  │  │
│  │              │  │              │  │                   │  │
│  │ Перехват     │  │ DirectX 9    │  │ RakNet/RakPeer    │  │
│  │ функций      │  │ Win32        │  │ Сетевой стек      │  │
│  │ vtable       │  │ Рендеринг    │  │ Протокол SAMP     │  │
│  └──────────────┘  └──────────────┘  └───────────────────┘  │
└─────────────────────────────────────────────────────────────┘
```

| Зависимость | Источник | Назначение |
|-------------|----------|-----------|
| **MinHook** | FetchContent (GitHub) | Перехват Present/Reset, SAMP Dialog |
| **ImGui** | FetchContent (GitHub, docking branch) | Overlay UI, debug windows |
| **SLikeNet** | vcpkg или manual | Сетевой движок (форк RakNet) |
| **DirectX 9** | Windows SDK | Рендеринг (встроен, не нужно устанавливать) |

---

## Удаление STUB блоков

### NexusNet.cpp

Найдите и **УДАЛИТЕ** этот блок (строки ~15-35):

```cpp
// ============================================================================
// Заглушки для SLikeNet (для компиляции без реальной библиотеки)
// В реальном проекте эти классы будут из SLikeNet
// ============================================================================
namespace RAKNET_NAMESPACE
{
    struct Packet { ... };
    class RakPeerInterface { ... };
}
```

**Замените на реальные импорты:**
```cpp
#include <SLikeNet/RakPeerInterface.h>
#include <SLikeNet/MessageIdentifiers.h>
#include <SLikeNet/RakNetTypes.h>
#include <SLikeNet/PacketHeaders.h>
```

Также найдите все заглушки вида:
```cpp
// Заглушка для демонстрации
m_peer = reinterpret_cast<RAKNET_NAMESPACE::RakPeerInterface*>(0x1);
```

**Замените на реальный код:**
```cpp
m_peer = RAKNET_NAMESPACE::RakPeerInterface::GetInstance();
m_peer->Initialize(1, 0);
m_peer->Startup(1, 0);
```

### OverlayManager.cpp

Найдите и **РАСКОММЕНТИРУЙТЕ** все блоки `// В реальном проекте:`:

**Блок инициализации ImGui (BeginImGuiFrame):**
```cpp
// В реальном проекте:
// ImGui_ImplDX9_NewFrame();
// ImGui_ImplWin32_NewFrame();
// ImGui::NewFrame();
```

**Раскомментируйте:**
```cpp
ImGui_ImplDX9_NewFrame();
ImGui_ImplWin32_NewFrame();
ImGui::NewFrame();
```

**Блок рендеринга (EndImGuiFrame):**
```cpp
// В реальном проекте:
// ImGui::Render();
// ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
```

**Раскомментируйте:**
```cpp
ImGui::Render();
ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
```

**Блок RenderNetworkStats:**
Все ImGui вызовы закомментированы — раскомментируйте их.

---

## Решение проблем

### Ошибка: "FetchContent failed for MinHook"

Проверьте интернет-соединение. Если GitHub недоступен:
```bash
# Скачайте вручную
cd C:\nexus\samp-nexus-core
git clone https://github.com/TsudaKageyu/minhook.git extern/minhook
```

### Ошибка: "Cannot find d3d9.h"

DirectX 9 SDK должен быть в Windows SDK. Если отсутствует:
1. Откройте Visual Studio Installer
2. Modify → Individual Components
3. Найдите "Windows 10/11 SDK" и установите

### Ошибка: "SLikeNet not found"

Используйте vcpkg:
```bash
.\vcpkg install slikenet:x64-windows
cmake -B build -DNEXUS_CORE_USE_VCPKG=ON -DCMAKE_TOOLCHAIN_FILE=C:\vcpkg\scripts\buildsystems\vcpkg.cmake
```

### DLL не загружается в GTA:SA

1. Проверьте что используете Ultimate ASI Loader
2. Скопируйте `nexus_core.asi` в `scripts\` директорию
3. Запустите игру от имени администратора
4. Проверьте `nexus_core.log` для ошибок

### Краш при инициализации

1. Увеличьте задержку в `dllmain.cpp`:
   ```cpp
   std::this_thread::sleep_for(std::chrono::seconds(5)); // вместо 3
   ```
2. Запустите через x64dbg для отладки
3. Проверьте `OutputDebugString` в DebugView

---

## Проверка сборки

После успешной сборки проверьте:

```bash
# Проверить что DLL экспортирует функции
dumpbin /exports build\src\Release\nexus_core.asi

# Ожидаемый вывод:
# NexusCore_GetVersion
# NexusCore_IsInitialized
# NexusCore_InitFailed
# NexusCore_GetError
```

---

## Быстрая сборка (одной командой)

```bash
cd C:\nexus\samp-nexus-core && ^
cmake -B build -DCMAKE_BUILD_TYPE=Release && ^
cmake --build build --config Release && ^
echo "Готово: build\src\Release\nexus_core.asi"
```
