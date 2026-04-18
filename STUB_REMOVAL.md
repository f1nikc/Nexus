# УДАЛЕНИЕ STUB БЛОКОВ (Stage 4: Переход к реальным библиотекам)

Этот документ описывает **КАЖДЫЙ** stub блок который нужно удалить или заменить
при переходе от заглушек к реальным MinHook, ImGui и SLikeNet.

---

## 1. NexusNet.cpp — SLikeNet Stubs

### Блок 1: Заглушки классов SLikeNet (строки ~15-50)

**НАЙТИ:**
```cpp
// ============================================================================
// Заглушки для SLikeNet (для компиляции без реальной библиотеки)
// В реальном проекте эти классы будут из SLikeNet
// ============================================================================
namespace RAKNET_NAMESPACE
{
    struct Packet
    {
        uint8_t* data;
        uint32_t length;
        uint64_t guid;
        uint32_t systemAddress;
    };

    class RakPeerInterface
    {
    public:
        virtual ~RakPeerInterface() = default;
        virtual bool Initialize(...) = 0;
        virtual void Startup(...) = 0;
        virtual void Connect(...) = 0;
        // ... и так далее
    };
}
```

**УДАЛИТЬ ПОЛНОСТЬЮ и ЗАМЕНИТЬ на:**
```cpp
// Реальные импорты SLikeNet
#include <SLikeNet/RakPeerInterface.h>
#include <SLikeNet/MessageIdentifiers.h>
#include <SLikeNet/RakNetTypes.h>
#include <SLikeNet/PacketHeaders.h>
#include <SLikeNet/RakNetStatistics.h>
```

### Блок 2: Заглушка создания peer (строка ~90)

**НАЙТИ:**
```cpp
// Заглушка для демонстрации
m_peer = reinterpret_cast<RAKNET_NAMESPACE::RakPeerInterface*>(0x1); // Не nullptr
```

**ЗАМЕНИТЬ на:**
```cpp
// Реальное создание SLikeNet peer
m_peer = RAKNET_NAMESPACE::RakPeerInterface::GetInstance();
if (!m_peer)
{
    m_event_callback && m_event_callback(NetworkEvent::ConnectionFailed, "Failed to create RakPeer");
    return false;
}

m_peer->Initialize(1, 0);  // 1 соединение, динамический порт
m_peer->Startup(1, 0);     // 1 поток, нормальный приоритет
```

### Блок 3: Заглушка Connect() (строки ~150-160)

**НАЙТИ:**
```cpp
// -----------------------------------------------------------------------
// Шаг 4: Инициируем подключение через SLikeNet
// -----------------------------------------------------------------------
// В реальном проекте:
// m_peer->Connect(
//     server_info.address.c_str(),
//     server_info.port,
//     server_info.password.c_str(),
//     static_cast<int>(server_info.password.length())
// );
```

**РАСКОММЕНТИРОВАТЬ (удалить // комментарии):**
```cpp
m_peer->Connect(
    server_info.address.c_str(),
    server_info.port,
    server_info.password.c_str(),
    static_cast<int>(server_info.password.length())
);
```

### Блок 4: Заглушка Receive() в NetworkThreadMain() (строки ~480-500)

**НАЙТИ:**
```cpp
// Заглушка — эмулируем получение пакета
RAKNET_NAMESPACE::Packet* packet = nullptr;

// Если пакет получен — обрабатываем
if (packet)
{
    HandlePacket(packet);
    
    // Освобождаем память пакета (SLikeNet аллоцирует внутри)
    // m_peer->DeallocatePacket(packet);
}
else
{
    // Нет пакетов — спим 1ms чтобы не нагружать CPU
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
}
```

**ЗАМЕНИТЬ на:**
```cpp
RAKNET_NAMESPACE::Packet* packet = m_peer->Receive();

if (packet)
{
    HandlePacket(packet);
    m_peer->DeallocatePacket(packet);
}
else
{
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
}
```

### Блок 5: Заглушка Send() (строки ~420-430)

**НАЙТИ:**
```cpp
// В реальном проекте:
// return m_peer->Send(
//     reinterpret_cast<const char*>(data),
//     static_cast<uint32_t>(size),
//     HIGH_PRIORITY,
//     0,
//     m_server_guid,
//     false
// );

m_packets_sent.fetch_add(1, std::memory_order_relaxed);
return true;
```

**ЗАМЕНИТЬ на:**
```cpp
bool result = m_peer->Send(
    reinterpret_cast<const char*>(data),
    static_cast<uint32_t>(size),
    HIGH_PRIORITY,
    RELIABLE_ORDERED,
    0,  //broadcastChannel
    m_server_info.address.c_str(),
    m_server_info.port,
    false
);

if (result)
{
    m_packets_sent.fetch_add(1, std::memory_order_relaxed);
}
return result;
```

### Блок 6: Заглушка ping/GetPacketLoss (строки ~440-450)

**НАЙТИ:**
```cpp
uint32_t NexusNet::ping() const noexcept
{
    if (!m_peer) return 0;
    // return m_peer->GetAveragePing();
    return m_ping_ms.load(std::memory_order_relaxed);
}

float NexusNet::packet_loss_percent() const
{
    if (!m_peer) return 0.0f;
    // return m_peer->GetPacketLoss() * 100.0f;
    // ... заглушка вычисления
}
```

**ЗАМЕНИТЬ на:**
```cpp
uint32_t NexusNet::ping() const noexcept
{
    if (!m_peer) return 0;
    return m_peer->GetAveragePing();
}

float NexusNet::packet_loss_percent() const
{
    if (!m_peer) return 0.0f;
    RakNetStatistics* stats = m_peer->GetStatistics(m_server_guid);
    if (stats)
    {
        return stats->packetloss * 100.0f;
    }
    return 0.0f;
}
```

---

## 2. OverlayManager.cpp — ImGui Stubs

### Блок 1: Заглушка InitializeImGui() (строки ~250-280)

**НАЙТИ:**
```cpp
bool OverlayManager::InitializeImGui(IDirect3DDevice9* device)
{
    std::cout << "[Overlay] Initializing ImGui...\n";
    
    // ========================================================================
    // В реальном проекте:
    // 
    // IMGUI_CHECKVERSION();
    // ImGui::CreateContext();
    // ImGuiIO& io = ImGui::GetIO();
    // io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    // 
    // // Инициализируем backend
    // ImGui_ImplWin32_Init(GetForegroundWindow());
    // ImGui_ImplDX9_Init(device);
    // 
    // // Загружаем шрифт с кириллицей
    // if (m_config.font.enable_cyrillic)
    // {
    //     ImFontConfig font_cfg;
    //     font_cfg.OversampleH = 2;
    //     font_cfg.OversampleV = 1;
    //     io.Fonts->AddFontFromFileTTF(
    //         "C:\\Windows\\Fonts\\arial.ttf", 
    //         m_config.font.font_size,
    //         &font_cfg,
    //         io.Fonts->GetGlyphRangesCyrillic()
    //     );
    // }
    // ========================================================================
    
    m_imgui_initialized = true;
    std::cout << "[Overlay] ImGui initialized successfully\n";
    return true;
}
```

**ЗАМЕНИТЬ на (раскомментировать):**
```cpp
bool OverlayManager::InitializeImGui(IDirect3DDevice9* device)
{
    std::cout << "[Overlay] Initializing ImGui...\n";
    
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    
    // Инициализируем backend
    ImGui_ImplWin32_Init(GetForegroundWindow());
    ImGui_ImplDX9_Init(device);
    
    // Стили
    ImGui::StyleColorsDark();
    
    // Загружаем шрифт с кириллицей
    io.Fonts->Clear();
    if (m_config.font.enable_cyrillic)
    {
        ImFontConfig font_cfg;
        font_cfg.OversampleH = 2;
        font_cfg.OversampleV = 1;
        io.Fonts->AddFontFromFileTTF(
            "C:\\Windows\\Fonts\\arial.ttf", 
            m_config.font.font_size,
            &font_cfg,
            io.Fonts->GetGlyphRangesCyrillic()
        );
    }
    
    m_imgui_initialized = true;
    std::cout << "[Overlay] ImGui initialized successfully\n";
    return true;
}
```

### Блок 2: Заглушка BeginImGuiFrame() (строки ~290-300)

**НАЙТИ:**
```cpp
void OverlayManager::BeginImGuiFrame()
{
    if (!m_imgui_initialized) return;
    
    // В реальном проекте:
    // ImGui_ImplDX9_NewFrame();
    // ImGui_ImplWin32_NewFrame();
    // ImGui::NewFrame();
    
    // ... FPS calculation ...
}
```

**ЗАМЕНИТЬ на:**
```cpp
void OverlayManager::BeginImGuiFrame()
{
    if (!m_imgui_initialized) return;
    
    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    
    // ... FPS calculation ...
}
```

### Блок 3: Заглушка EndImGuiFrame() (строки ~320-330)

**НАЙТИ:**
```cpp
void OverlayManager::EndImGuiFrame(IDirect3DDevice9* device)
{
    if (!m_imgui_initialized) return;
    
    // ========================================================================
    // В реальном проекте:
    // 
    // ImGui::Render();
    // ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    // ========================================================================
    
    // Заглушка — в реальном проекте ImGui сам рендерит
}
```

**ЗАМЕНИТЬ на:**
```cpp
void OverlayManager::EndImGuiFrame(IDirect3DDevice9* device)
{
    if (!m_imgui_initialized) return;
    
    ImGui::Render();
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
}
```

### Блок 4: Заглушка RenderNetworkStats() (строки ~340-380)

**НАЙТИ:** Все ImGui вызовы закомментированы.

**ЗАМЕНИТЬ:** Удалить `// ` комментарии и использовать реальный ImGui код:
```cpp
void OverlayManager::RenderNetworkStats()
{
    auto& net = NexusNet::instance();
    const auto& queue = net.packet_queue();
    
    ImGui::SetNextWindowPos(m_config.network_stats_pos, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(m_config.network_stats_size, ImGuiCond_FirstUseEver);
    
    if (ImGui::Begin("Network Stats", nullptr, ImGuiWindowFlags_NoCollapse))
    {
        ConnectionState state = net.connection_state();
        const char* state_str = "Unknown";
        switch (state) {
            case ConnectionState::Idle: state_str = "Idle"; break;
            case ConnectionState::Connecting: state_str = "Connecting"; break;
            case ConnectionState::Connected: state_str = "Connected"; break;
            case ConnectionState::Initialized: state_str = "Initialized"; break;
            case ConnectionState::Disconnected: state_str = "Disconnected"; break;
        }
        
        ImGui::Text("Connection: %s", state_str);
        ImGui::Text("Ping: %u ms", net.ping());
        ImGui::Text("Packet Loss: %.2f%%", net.packet_loss_percent());
        ImGui::Separator();
        
        ImGui::Text("Queue Stats:");
        ImGui::Text("  Enqueued: %zu", queue.total_enqueued());
        ImGui::Text("  Dequeued: %zu", queue.total_dequeued());
        ImGui::Text("  Dropped:  %zu", queue.dropped_count());
        ImGui::Text("  Current:  %zu", queue.size());
        ImGui::Separator();
        
        ImGui::Text("Packets Sent: %zu", net.packets_sent());
        ImGui::Text("Packets Received: %zu", net.packets_received());
    }
    ImGui::End();
}
```

### Блок 5: Аналогично для RenderDialogStats(), RenderPluginStatus(), etc.

Все ImGui вызовы закомментированы — **раскомментировать каждый блок**.

### Блок 6: Заглушка LoadFont() и SetupCyrillicGlyphRanges()

**НАЙТИ:**
```cpp
bool OverlayManager::LoadFont(const FontConfig& config)
{
    // В реальном проекте:
    // ImGuiIO& io = ImGui::GetIO();
    // ...
    return true;
}

void OverlayManager::SetupCyrillicGlyphRanges()
{
    // В реальном проекте настраиваем диапазоны символов для кириллицы
    // static const ImWchar cyrillic_ranges[] = { ... };
}
```

**ЗАМЕНИТЬ на реальный код или УДАЛИТЬ** (если шрифты загружаются в InitializeImGui).

---

## 3. dllmain.cpp — Что НЕ нужно менять

В `dllmain.cpp` **НЕТ STUB БЛОКОВ** — он написан с использованием реальных API:
- MinHook (`MH_Initialize`, `MH_CreateHook`, `MH_EnableHook`)
- Windows API (`CreateThread`, `GetModuleHandle`, `OutputDebugString`)

Единственное что может потребовать изменения — **pattern scanning** для SAMP Dialog хука:

```cpp
// Заглушка — в реальном проекте здесь pattern scanning
void* closeDialogAddr = nullptr;
```

**ЗАМЕНИТЬ на:** Реальный pattern scanning код или hardcode адрес (если известен).

---

## Чеклист удаления STUB

- [ ] NexusNet.cpp: Удалить namespace RAKNET_NAMESPACE stubs
- [ ] NexusNet.cpp: Заменить `reinterpret_cast<...*>(0x1)` на `RakPeerInterface::GetInstance()`
- [ ] NexusNet.cpp: Раскомментировать `m_peer->Connect(...)`
- [ ] NexusNet.cpp: Заменить `Receive()` заглушку на реальный вызов
- [ ] NexusNet.cpp: Заменить `Send()` заглушку на реальный вызов
- [ ] NexusNet.cpp: Заменить `GetAveragePing()` / `GetPacketLoss()` заглушки
- [ ] OverlayManager.cpp: Раскомментировать `ImGui::CreateContext()` и инициализацию
- [ ] OverlayManager.cpp: Раскомментировать `ImGui_ImplDX9_NewFrame()` и т.д.
- [ ] OverlayManager.cpp: Раскомментировать `ImGui::Render()` + `RenderDrawData()`
- [ ] OverlayManager.cpp: Раскомментировать все `Render*Stats()` ImGui вызовы
- [ ] dllmain.cpp: Добавить pattern scanning для SAMP Dialog hook
- [ ] Скомпилировать — не должно быть ошибок линковки

---

## После удаления всех STUB

Запустите полную сборку:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Если ошибок нет — **поздравляю**, проект собран с реальными библиотеками!
