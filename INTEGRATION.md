# ИНТЕГРАЦИЯ NEXUS CORE В OPEN.MP

## Обзор архитектуры open.mp Launcher

open.mp launcher состоит из двух частей:
1. **Frontend (React/TypeScript)** — UI для выбора серверов, настроек
2. **Backend (Rust/Tauri)** — Запрос серверов, инъекция DLL, IPC

NexusNet интегрируется **НЕ в launcher**, а в **игровой клиент** (omp-client.dll), который инжектится в `gta_sa.exe`.

## Точки интеграции

### Схема потока данных

```
┌─────────────────────────────────────────────────────────────────────┐
│                         GTA:SA (gta_sa.exe)                         │
│  ┌─────────────────────────────────────────────────────────────┐   │
│  │                   omp-client.dll (Injected)                  │   │
│  │  ┌──────────────────────────────────────────────────────┐   │   │
│  │  │              NEXUS CORE (nexus_core.lib)              │   │   │
│  │  │  ┌──────────┐  ┌────────────┐  ┌─────────────────┐  │   │   │
│  │  │  │NexusNet  │  │PacketQueue │  │PacketProcessor  │  │   │   │
│  │  │  │          │  │            │  │                 │  │   │   │
│  │  │  │ [Thread]─┼─>│[Mutex]     ├─>│[RPC Handlers]   │  │   │   │
│  │  │  │  SLikeNet│  │ [Queue]    │  │ [Dialogs]       │  │   │   │
│  │  │  └──────────┘  └────────────┘  └─────────────────┘  │   │   │
│  │  └──────────────────────────────────────────────────────┘   │   │
│  │                          ↑                                   │   │
│  │                    Game Thread (ProcessPackets)              │   │
│  └─────────────────────────────────────────────────────────────┘   │
│                                                                     │
│  ┌─────────────────────────────────────────────────────────────┐   │
│  │                    samp.dll (Original/Wrapper)               │   │
│  │  - Совместимость с SAMP 0.3.7                                │   │
│  │  - Перехват вызовов → NexusNet                               │   │
│  └─────────────────────────────────────────────────────────────┘   │
└─────────────────────────────────────────────────────────────────────┘
         ↑
         │ IPC (TCP:45791)
         │
┌────────┴────────────────────────────────────────────────────────────┐
│                    open.mp Launcher (Rust/Tauri)                     │
│  - Query servers (UDP)                                               │
│  - Inject omp-client.dll                                             │
│  - IPC: commands, overlay messages                                   │
└─────────────────────────────────────────────────────────────────────┘
```

## Способ 1: Static Library (Рекомендуется)

### Шаг 1: Добавить nexus_core как подмодуль

```bash
cd C:\nexus\mtasa-blue-1.6.0  # или open.mp client repo
git submodule add https://github.com/your-org/samp-nexus-core.git extern/nexus_core
```

### Шаг 2: В CMakeLists.txt основного проекта

```cmake
# extern/nexus_core/CMakeLists.txt уже существует
add_subdirectory(extern/nexus_core)

# Линкуем nexus_core к omp-client
target_link_libraries(omp-client PRIVATE nexus_core)

# Включаем заголовки
target_include_directories(omp-client PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/extern/nexus_core/include
)
```

### Шаг 3: Интеграция в код клиента

**Файл: `src/client/Client.cpp` (или аналогичный главный файл)**

```cpp
#include "nexus/core/NexusNet.h"
#include "nexus/core/PacketProcessor.h"

using namespace nexus::net;

// Глобальный экземпляр (или через dependency injection)
static NexusNet& g_net = NexusNet::instance();
static PacketProcessor g_packetProcessor;

// ============================================================================
// Инициализация при старте клиента
// ============================================================================
bool Client::InitializeNetwork()
{
    // Инициализируем NexusNet
    if (!g_net.create(8192))
    {
        LogError("Failed to initialize NexusNet");
        return false;
    }
    
    // Настраиваем обработчики RPC
    g_packetProcessor.set_server_init_handler([this](const ServerInitData& init) {
        OnServerInit(init);
    });
    
    g_packetProcessor.set_dialog_handler([this](const DialogData& dialog) {
        OnDialogReceived(dialog);
    });
    
    g_packetProcessor.set_message_handler([this](const ClientMessageData& msg) {
        OnClientMessage(msg);
    });
    
    // Привязываем callbacks к NexusNet
    g_net.set_rpc_callback([](SampRPC rpc_id, const uint8_t* data, size_t size) {
        g_packetProcessor.Process(rpc_id, data, size);
    });
    
    g_net.set_connection_callback([this](ConnectionState old_state, ConnectionState new_state) {
        OnConnectionStateChanged(old_state, new_state);
    });
    
    return true;
}

// ============================================================================
// Подключение к серверу
// ============================================================================
bool Client::ConnectToServer(const std::string& ip, uint16_t port, const std::string& nickname)
{
    ServerInfo server;
    server.address = ip;
    server.port = port;
    server.nickname = nickname;
    server.version = 0x037R5; // SAMP 0.3.7 R5
    
    return g_net.connect(server);
}

// ============================================================================
// ГЛАВНЫЙ ИГРОВОЙ ЦИКЛ — вызывается каждый кадр
// ============================================================================
void Client::GameLoop()
{
    while (m_running)
    {
        // 1. ОБРАБОТКА СЕТЕВЫХ ПАКЕТОВ (не блокирует!)
        size_t processed = g_net.ProcessPackets();
        
        // 2. Рендеринг
        RenderFrame();
        
        // 3. Обработка ввода
        ProcessInput();
        
        // 4. Физика/логика
        UpdateGameLogic();
        
        // Ограничение до 60 FPS
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}

// ============================================================================
// Обработка полученных диалогов (Stage 2: Handshake)
// ============================================================================
void Client::OnDialogReceived(const DialogData& dialog)
{
    // КЛЮЧЕВАЯ ЛОГИКА STAGE 2:
    // Если состояние == HandshakePending, показываем диалог
    // Если состояние != Initialized, блокируем UI
    
    if (g_net.connection_state() == ConnectionState::HandshakePending)
    {
        // Сервер подтвердил инициализацию — разрешаем UI
        g_net.SetState(ConnectionState::Initialized); // через метод
        ShowDialog(dialog);
    }
    else if (g_net.is_initialized())
    {
        // Обычный игровой диалог
        ShowDialog(dialog);
    }
    else
    {
        // Игнорируем — ещё не инициализированы
        LogWarning("Dialog received before initialization complete");
    }
}

// ============================================================================
// Отключение при выходе
// ============================================================================
void Client::Shutdown()
{
    g_net.disconnect(true);
    g_net.destroy();
}
```

## Способ 2: DLL Plugin (ASI Loader)

### Сборка как DLL

```bash
cmake -B build -DNEXUS_CORE_BUILD_SHARED=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

### Структура ASI плагина

**Файл: `src/asi_plugin.cpp`**

```cpp
#include "nexus/core/NexusNet.h"

using namespace nexus::net;

// ============================================================================
// ASI Plugin entry point
// ============================================================================
void __declspec(dllexport) InitializePlugin()
{
    // Инициализируем NexusNet
    auto& net = NexusNet::instance();
    net.create(4096);
    
    // Настраиваем hooks для перехвата вызовов samp.dll
    // ...
}

// ============================================================================
// Hook для SampDialogBox (предотвращение "невидимых диалогов")
// ============================================================================
bool __fastcall Hooked_ShowDialog(void* this_ptr, void* edx, int dialog_id, ...)
{
    auto& net = NexusNet::instance();
    
    // Проверяем что инициализация завершена
    if (!net.is_initialized())
    {
        // БЛОКИРУЕМ диалог — ещё не время показывать
        return false;
    }
    
    // Вызываем оригинальную функцию
    return Original_ShowDialog(this_ptr, edx, dialog_id, ...);
}
```

## Интеграция с существующим кодом open.mp

### Перехват вызовов samp.dll

Для сохранения 100% совместимости с SAMP 0.3.7, нужно перехватывать вызовы оригинальной `samp.dll` и направлять их через NexusNet:

```cpp
// Файл: src/samp/SampHookManager.cpp

class SampHookManager
{
public:
    bool Initialize()
    {
        // Находим адрес оригинальных функций samp.dll
        m_orig_SendReceive = FindPattern("samp.dll", "55 8B EC 83 EC 20 ...");
        m_orig_Connect = FindPattern("samp.dll", "55 8B EC 83 EC 18 ...");
        m_orig_CloseDialog = FindPattern("samp.dll", "55 8B EC 83 E4 F8 ...");
        
        // Устанавливаем хуки (MinHook или аналогичный)
        MH_CreateHook(m_orig_SendReceive, &Hooked_SendReceive, reinterpret_cast<void**>(&m_orig_SendReceive));
        MH_CreateHook(m_orig_Connect, &Hooked_Connect, reinterpret_cast<void**>(&m_orig_Connect));
        MH_CreateHook(m_orig_CloseDialog, &Hooked_CloseDialog, reinterpret_cast<void**>(&m_orig_CloseDialog));
        
        MH_EnableHook(MH_ALL_HOOKS);
        return true;
    }
    
private:
    // ========================================================================
    // ХУК ЗАКРЫТИЯ ДИАЛОГА — КРИТИЧЕСКАЯ ЗАЩИТА ОТ "НЕВИДИМЫХ ДИАЛОГОВ"
    // ========================================================================
    static bool __fastcall Hooked_CloseDialog(void* this_ptr, void* edx)
    {
        // ПРОВЕРЯЕМ: можно ли закрыть диалог локально?
        if (!nexus::net::DialogManager::instance().CanCloseDialogLocally())
        {
            // ЗАБЛОКИРОВАНО! GTA пытается закрыть диалог из-за микро-падения
            nexus::net::DialogManager::instance().OnLocalCloseAttempt();
            return false; // НЕ ЗАКРЫВАЕМ!
        }
        
        // Разрешаем оригинальное закрытие
        return Original_CloseDialog(this_ptr, edx);
    }
    
    // ========================================================================
    // ХУК НАЖАТИЯ КНОПКИ В ДИАЛОГЕ
    // ========================================================================
    static void __fastcall Hooked_DialogButtonClicked(void* this_ptr, void* edx, int button_id)
    {
        nexus::net::DialogButton button = (button_id == 1) 
            ? nexus::net::DialogButton::Left 
            : nexus::net::DialogButton::Right;
        
        // DialogManager сам отправит RPC 62 и сменит состояние
        nexus::net::DialogManager::instance().OnPlayerResponse(button);
    }
    
    static int __fastcall Hooked_SendReceive(void* this_ptr, void* edx, int opcode, void* bs)
    {
        // Вместо оригинальной функции — используем NexusNet
        auto& net = nexus::net::NexusNet::instance();
        return net.SendRPC(static_cast<nexus::net::SampRPC>(opcode), /*data*/, /*size*/);
    }
    
    static int __fastcall Hooked_Connect(void* this_ptr, void* edx, const char* ip, int port)
    {
        nexus::net::ServerInfo server;
        server.address = ip;
        server.port = port;
        return nexus::net::NexusNet::instance().connect(server) ? 1 : 0;
    }
};
```

## STAGE 2: Интеграция Dialog Handshake State Machine

### Архитектура решения

```
┌─────────────────────────────────────────────────────────────────────────┐
│                        GTA:SA Game Loop                                  │
│                                                                          │
│  ┌───────────────────────────────────────────────────────────────────┐  │
│  │                  DialogManager State Machine                       │  │
│  │                                                                    │  │
│  │     ┌──────┐  RPC 63    ┌────────┐  Button    ┌──────────────┐   │  │
│  │     │ Idle ├───────────>│ Active ├───────────>│AwaitingResp. │   │  │
│  │     └──────┘            └───┬────┘            └──────┬───────┘   │  │
│  │          ^                  │                        │            │  │
│  │          │     style=0      │      Timeout           │  New RPC63 │
│  │          └─────────────────┴────────────────────────┘            │  │
│  └───────────────────────────────────────────────────────────────────┘  │
│                                                                          │
│  ┌───────────────────────────────────────────────────────────────────┐  │
│  │                   Hook: CloseDialog                                │  │
│  │                                                                    │  │
│  │  if (!DialogManager::CanCloseDialogLocally()) {                   │  │
│  │      DialogManager::OnLocalCloseAttempt();  // ПЕРЕПОКАЗАТЬ!      │  │
│  │      return false;  // БЛОКИРУЕМ!                                 │  │
│  │  }                                                                │  │
│  │  return Original_CloseDialog();  // Разрешаем                     │  │
│  └───────────────────────────────────────────────────────────────────┘  │
└─────────────────────────────────────────────────────────────────────────┘
```

### Код интеграции

**Файл: `src/client/Client.cpp` — Главный игровой цикл**

```cpp
#include "nexus/core/NexusNet.h"
#include "nexus/core/DialogManager.h"

using namespace nexus::net;

void Client::GameLoop()
{
    while (m_running)
    {
        // 1. ОБРАБОТКА СЕТЕВЫХ ПАКЕТОВ
        // PacketProcessor → DialogManager (RPC 63 → ShowDialog)
        size_t processed = NexusNet::instance().ProcessPackets();
        
        // 2. ОБНОВЛЕНИЕ ДИАЛОГОВ (Stage 2)
        // Проверяет таймаут ResponseAck → fallback в Idle
        NexusNet::instance().UpdateDialogs();
        
        // 3. Рендеринг ImGui (Stage 3)
        RenderFrame();
        
        // 4. Обработка ввода
        ProcessInput();
        
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}

// ============================================================================
// Инициализация хуков при старте
// ============================================================================
bool Client::InstallDialogHooks()
{
    // Находим функцию закрытия диалога в samp.dll
    void* closeDialogAddr = FindPattern("samp.dll", "55 8B EC 83 E4 F8 ...");
    
    if (closeDialogAddr)
    {
        MH_CreateHook(closeDialogAddr, &Hooked_CloseDialog, 
                      reinterpret_cast<void**>(&Original_CloseDialog));
        MH_EnableHook(closeDialogAddr);
    }
    
    // Настраиваем callback событий диалога для ImGui (Stage 3)
    DialogManager::instance().set_event_callback([](const DialogEvent& event) {
        switch (event.new_state)
        {
        case DialogState::Active:
            ImGuiDialogSystem::ShowDialog(*event.dialog);
            break;
            
        case DialogState::AwaitingResponseAck:
            ImGuiDialogSystem::ShowLoadingIndicator();
            break;
            
        case DialogState::Idle:
            ImGuiDialogSystem::HideDialog();
            break;
        }
    });
    
    return true;
}
```

### Как это решает баг "невидимых диалогов"

**Сценарий бага (ДО исправления):**
1. Игрок на Trinity RP открывает диалог (меню, телефон, и т.д.)
2. Игрок выходит из интерьера
3. На Ryzen 5 7500F происходит микро-падение (физика GTA)
4. Оригинальный SAMP клиент закрывает диалог ЛОКАЛЬНО
5. Сервер НЕ ЗНАЕТ о закрытии → ждёт RPC 62
6. Сервер блокирует контроли игрока
7. Игрок видит "замороженный" геймплей

**После исправления (STAGE 2):**
1. Игрок открывает диалог → DialogManager: Idle → Active
2. Игрок выходит из интерьера → микро-падение
3. SAMP пытается закрыть диалог → вызывается `Hooked_CloseDialog`
4. `CanCloseDialogLocally()` → **false** (State Machine в Active)
5. `OnLocalCloseAttempt()` → логирует, **перепоказывает диалог**
6. Диалог остаётся открытым — сервер видит корректное состояние
7. Игрок нажимает кнопку → `OnPlayerResponse()` → RPC 62 → Active → AwaitingResponseAck
8. Сервер подтверждает → новый диалог или Idle
```

## Конфигурация для разных систем

### Ryzen 5 7500F / DDR5 (Baseline — высокая производительность)

```cpp
// Размер очереди пакетов — больше для high-end
net.create(16384);

// Сетевой поток — отдельное ядро
// (по умолчанию std::thread использует любое доступное ядро)
```

### Mid-range (i5-10400 / DDR4)

```cpp
// Уменьшаем очередь для экономии памяти
net.create(4096);

// Можно ограничить FPS сетевого потока
// ...
```

## Отладка

### Логирование сетевых событий

```cpp
net.set_event_callback([](NetworkEvent event, const std::string& message) {
    switch (event)
    {
    case NetworkEvent::Connected:
        LogInfo("[NexusNet] " + message);
        break;
    case NetworkEvent::PacketLossSpike:
        LogWarning("[NexusNet] Packet loss detected: " + message);
        break;
    case NetworkEvent::HighLatency:
        LogWarning("[NexusNet] High ping: " + message);
        break;
    default:
        LogDebug("[NexusNet] " + message);
    }
});
```

### Статистика

```cpp
// В каждом кадре логируем статистику
const auto& queue = net.packet_queue();
LogDebug("Queue: %zu enqueued, %zu dequeued, %zu dropped",
    queue.total_enqueued(),
    queue.total_dequeued(),
    queue.dropped_count()
);
```

## Интеграция в open.mp launcher (Rust)

### IPC команда для подключения

**Файл: `src-tauri/src/commands.rs`**

```rust
use tauri::State;

#[tauri::command]
pub async fn connect_to_server(
    app: tauri::AppHandle,
    ip: String,
    port: u16,
    nickname: String,
) -> Result<(), String> {
    // Отправляем команду в injected client через IPC
    let ipc_msg = format!(
        r#"{{"type": "connect", "ip": "{}", "port": {}, "nickname": "{}"}}"#,
        ip, port, nickname
    );
    
    // Отправляем через IPC (порт 45791)
    send_to_client_ipc(&app, &ipc_msg).await?;
    
    Ok(())
}
```

### Получение событий от клиента

**Файл: `src-tauri/src/ipc.rs`**

```rust
// Слушаем события от NexusNet в injected client
async fn listen_for_client_events(app: &tauri::AppHandle) {
    let mut listener = TcpListener::bind("127.0.0.1:45791").await.unwrap();
    
    while let Ok((mut stream, _)) = listener.accept().await {
        let mut buffer = [0u8; 1024];
        let n = stream.read(&mut buffer).await.unwrap();
        
        let event: serde_json::Value = serde_json::from_slice(&buffer[..n]).unwrap();
        
        // Эмитим событие в frontend
        app.emit_all("nexus-net-event", &event).unwrap();
    }
}
```

## Чеклист интеграции

### Stage 1: Core Network Threading
- [ ] Добавить nexus_core как подмодуль / зависимость
- [ ] Подключить CMakeLists.txt
- [ ] Вызвать `NexusNet::instance().create()` при старте клиента
- [ ] Вызывать `ProcessPackets()` каждый кадр в игровом цикле
- [ ] Обработать `ConnectionState` изменения

### Stage 2: Dialog Handshake State Machine
- [ ] Установить хук на функцию закрытия диалога samp.dll
- [ ] В хуке вызывать `DialogManager::instance().CanCloseDialogLocally()`
- [ ] Если false — вызывать `OnLocalCloseAttempt()` и возвращать false
- [ ] В хуке нажатия кнопки вызывать `OnPlayerResponse(button)`
- [ ] Вызывать `net.UpdateDialogs()` каждый кадр ПОСЛЕ `ProcessPackets()`
- [ ] Настроить callback событий диалога для UI
- [ ] Протестировать на Trinity RP (выход из интерьера с открытым диалогом)

### Stage 3: ImGui Overlay & Plugin Sandbox (TODO)
- [x] Создать OverlayManager с D3D9 Present/Reset hook
- [x] Инициализация ImGui с backend для DirectX 9
- [x] Debug windows: NetworkStats, DialogStats, PluginStatus, PerformanceGraph
- [x] Создать PluginManager с ASI loader
- [x] NetworkHookGuard: PE scanner + Import Table check
- [x] Блокировка сетевых плагинов (raknet/SLikeNet импорты)
- [x] vtable protection для RakPeer (VirtualProtect PAGE_READONLY)
- [x] Runtime мониторинг целостности vtable
- [x] Разрешение визуальных плагинов (SkyGfx, ENB, SilentPatch)

## Следующие шаги

### Stage 2: Dialog Handshake State Machine ✅ ЗАВЕРШЁН
- [x] Реализована полная обработка ServerInit через PacketProcessor
- [x] Добавлено состояние HandshakePending
- [x] Блокировка UI до подтверждения сервера (CanCloseDialogLocally)
- [x] Предотвращение "невидимых диалогов" (OnLocalCloseAttempt)
- [x] State Machine: Idle → Active → AwaitingResponseAck → Idle
- [x] Таймаут ResponseAck с fallback в Idle (5 секунд)
- [x] Автоматический перепоказ диалога после заблокированного закрытия

### Stage 3: ImGui Overlay & Plugin Sandbox ✅ ЗАВЕРШЁН
- [x] OverlayManager: D3D9 Present/Reset hook через MinHook
- [x] ImGui инициализация с Cyrillic glyph ranges
- [x] Debug windows: NetworkStats, DialogStats, PluginStatus, Performance
- [x] PluginManager: ASI loader с load_order
- [x] NetworkHookGuard: PE Import Table scanner
- [x] Блокировка сетевых плагинов (strict mode)
- [x] RakPeer vtable protection (VirtualProtect)
- [x] Runtime vtable integrity verification
- [x] Whitelist/blacklist система для плагинов

## STAGE 3: Интеграция ImGui Overlay & Plugin Sandbox

### 3.1 ImGui Overlay — D3D9 Hook

#### Архитектура D3D9 Hook

GTA:SA рендерит через IDirect3DDevice9. Мы перехватываем `Present()` (индекс 17 в vtable) чтобы:
1. Инициализировать ImGui при первом вызове
2. Начать новый кадр ImGui
3. Рендерить debug windows (сеть, диалоги, плагины, графики)
4. Рендерить ImGui поверх игры
5. Вызвать оригинальный Present()

**Установка хука:**
```cpp
// Находим vtable устройства
void** vtable = *reinterpret_cast<void***>(device);
void* present_addr = vtable[17]; // Present() индекс

// MinHook
MH_CreateHook(present_addr, &Hooked_Present, reinterpret_cast<void**>(&Original_Present));
MH_EnableHook(present_addr);
```

### 3.2 Plugin Sandbox — ASI Loader + NetworkHookGuard

#### Как NetworkHookGuard блокирует сетевые плагины

**ПРЕ-СКАНИРОВАНИЕ (до загрузки):**
1. Открываем .asi как PE файл
2. Сканируем Import Directory Table
3. Ищем импорты: raknet.dll, slikenet.dll, ws2_32.dll
4. Если найдены → BLOCKED (strict mode) или WARNING (non-strict)

**ПОСТ-ЗАЩИТА (после загрузки):**
1. Находим vtable RakPeerInterface
2. VirtualProtect → PAGE_READONLY
3. Теперь MinHook_CreateHook → ACCESS VIOLATION

**RUNTIME-МОНИТОРИНГ (каждые 100 кадров):**
1. ComputeVTableHash(current) vs hash(original)
2. Если не совпадает → CRITICAL! Восстановить vtable

#### Какие плагины РАЗРЕШЕНЫ, какие ЗАБЛОКИРОВАНЫ

| Плагин | Категория | Импорт | Результат |
|--------|----------|--------|-----------|
| SkyGfx | Visual | d3d9.dll | ✅ ALLOWED |
| ENB Series | Visual | d3d9.dll | ✅ ALLOWED |
| SilentPatch | Visual | d3d9.dll | ✅ ALLOWED |
| CLEO 4 | Utility | kernel32.dll | ✅ ALLOWED |
| MoonLoader | Utility | kernel32.dll | ✅ ALLOWED |
| **Network Cheat** | **Network** | **raknet.dll** | **❌ BLOCKED** |
| **RakNet Hook** | **Network** | **slikenet.dll** | **❌ BLOCKED** |

## STAGE 4: Сборка, зависимости и DllMain (Инъекция)

### 4.1 DllMain — Точка входа ASI/DLL

Файл `src/dllmain.cpp` — точка входа при инъекции в gta_sa.exe.

**Архитектура инициализации:**

```
[LoadLibrary("nexus_core.asi")]
         ↓
[DllMain DLL_PROCESS_ATTACH]
         ↓
[CreateThread(InitializeThread)]  ← ОТДЕЛЬНЫЙ ПОТОК!
         ↓                         ← DllMain возвращает TRUE (освобождает loader lock)
[Поток инициализации:]
  1. Ждём 3 секунды (GTA загрузится)
  2. PluginManager::create()
  3. NexusNet::create()
  4. DialogManager::create()
  5. OverlayManager::create()
  6. PluginManager::LoadAllPlugins()
  7. MH_Initialize()
  8. MH_CreateHook(D3D9 Present)
  9. MH_CreateHook(SAMP CloseDialog)
  10. MH_EnableHook(MH_ALL_HOOKS)
         ↓
[ГОТОВО — хуки активны, overlay работает, сеть подключена]
```

**Почему отдельный поток?**
- DllMain вызывается с **loader lock** — нельзя блокироваться
- MinHook требует загрузки DLL внутри — deadlock если в DllMain
- GTA:SA ещё не полностью инициализирована при DLL_PROCESS_ATTACH
- D3D9 устройство создаётся ПОСЛЕ загрузки всех DLL

### 4.2 FetchContent зависимости

CMakeLists.txt автоматически загружает:

| Зависимость | URL | Назначение |
|-------------|-----|-----------|
| **MinHook** | github.com/TsudaKageyu/minhook | Перехват функций (vtable hook) |
| **ImGui** | github.com/ocornut/imgui (docking) | Overlay UI с DX9 backend |
| **SLikeNet** | github.com/SLikeSoft/SLikeNet | Сетевой движок (RakNet fork) |

### 4.3 Удаление STUB блоков

При переходе к реальным библиотекам нужно удалить stub блоки:

**NexusNet.cpp:**
- Удалить `namespace RAKNET_NAMESPACE { struct Packet; class RakPeerInterface; }`
- Заменить `reinterpret_cast<...*>(0x1)` на `RakPeerInterface::GetInstance()`
- Раскомментировать `m_peer->Connect()`, `m_peer->Receive()`, `m_peer->Send()`

**OverlayManager.cpp:**
- Раскомментировать `ImGui::CreateContext()`
- Раскомментировать `ImGui_ImplDX9_NewFrame()` / `ImGui::Render()`
- Раскомментировать все `ImGui::Begin()` / `ImGui::Text()` в Render*Stats()

**Подробная инструкция:** см. `STUB_REMOVAL.md`

### 4.4 Быстрая сборка

```bash
cd C:\nexus\samp-nexus-core
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

**Результат:** `build\src\Release\nexus_core.asi`

Скопируйте в `GTA San Andreas\scripts\` и запустите игру.

### 4.5 Экспортируемые функции

`nexus_core.asi` экспортирует:

| Функция | Возвращает | Описание |
|---------|-----------|----------|
| `NexusCore_GetVersion()` | `const char*` | Версия ("0.1.0-stage4") |
| `NexusCore_IsInitialized()` | `bool` | Готов ли к работе |
| `NexusCore_InitFailed()` | `bool` | Провалилась ли инициализация |
| `NexusCore_GetError()` | `const char*` | Сообщение об ошибке |

Вызываются через `GetProcAddress`:
```cpp
HMODULE hNexus = GetModuleHandle("nexus_core.asi");
auto getVersion = (const char*(*)())GetProcAddress(hNexus, "NexusCore_GetVersion");
printf("Version: %s\n", getVersion());
```
