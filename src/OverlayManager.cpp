/**
 * @file OverlayManager.cpp
 * @brief Реализация ImGui Overlay для GTA:SA DirectX 9 (Stage 3)
 * 
 * ЭТОТ ФАЙЛ РЕАЛИЗУЕТ:
 * 1. Перехват IDirect3DDevice9::Present() и Reset()
 * 2. Инициализацию ImGui с backend для DirectX 9
 * 3. Рендеринг окон отладки поверх игры
 * 4. Поддержку кириллицы для русских серверов
 * 
 * АРХИТЕКТУРА D3D9 HOOK:
 * 
 * vtable IDirect3DDevice9:
 *   [0]   QueryInterface
 *   [1]   AddRef
 *   [2]   Release
 *   ...
 *   [17]  Present          <- ПЕРЕХВАТЫВАЕМ
 *   [16]  Reset            <- ПЕРЕХВАТЫВАЕМ
 * 
 * MinHook заменяет указатели в vtable на наши функции.
 * Наши функции вызывают оригинальные после выполнения нашего кода.
 * 
 * ВАЖНО: ImGui рендерится ПОСЛЕ рендеринга игры но ДО Present().
 * Это гарантирует что overlay поверх всего.
 */

#include "OverlayManager.h"
#include "nexus/core/NexusNet.h"
#include "nexus/core/DialogManager.h"

// ImGui includes (в реальном проекте подключить ImGui)
// #include <imgui.h>
// #include <imgui_impl_dx9.h>
// #include <imgui_impl_win32.h>

// DirectX 9
#include <d3d9.h>
#pragma comment(lib, "d3d9.lib")

// Windows
#include <windows.h>
#include <iostream>
#include <chrono>
#include <cmath>

using namespace nexus::overlay;
using namespace nexus::net;

// ============================================================================
// Глобальные указатели на оригинальные функции (для MinHook)
// ============================================================================
using PresentFn = HRESULT(__thiscall*)(IDirect3DDevice9*, void*, void*, void*, void*);
using ResetFn = HRESULT(__thiscall*)(IDirect3DDevice9*, void*);

static PresentFn Original_Present = nullptr;
static ResetFn   Original_Reset   = nullptr;

// ============================================================================
// Singleton
// ============================================================================
OverlayManager& OverlayManager::instance()
{
    static OverlayManager instance;
    return instance;
}

OverlayManager::OverlayManager() = default;

OverlayManager::~OverlayManager()
{
    destroy();
}

// ============================================================================
bool OverlayManager::create(const OverlayConfig& config)
{
    if (m_initialized)
    {
        return true;
    }
    
    m_config = config;
    m_state = config.initial_state;
    m_initialized = true;
    
    std::cout << "[Overlay] Initialized with config\n";
    std::cout << "  Toggle key: F" << (config.toggle_key - 0x6F) << "\n";
    std::cout << "  Initial state: " << static_cast<int>(m_state) << "\n";
    std::cout << "  Cyrillic: " << (config.font.enable_cyrillic ? "yes" : "no") << "\n";
    
    return true;
}

// ============================================================================
void OverlayManager::destroy()
{
    if (!m_initialized)
    {
        return;
    }
    
    // ========================================================================
    // Очищаем ImGui ресурсы
    // ========================================================================
    if (m_imgui_initialized)
    {
        // В реальном проекте:
        // ImGui_ImplDX9_Shutdown();
        // ImGui_ImplWin32_Shutdown();
        // ImGui::DestroyContext();
        
        m_imgui_initialized = false;
    }
    
    m_initialized = false;
    std::cout << "[Overlay] Destroyed\n";
}

// ============================================================================
// D3D9 HOOK: Present() — ГЛАВНАЯ ФУНКЦИЯ РЕНДЕРИНГА
// ============================================================================
void OverlayManager::OnPresent(IDirect3DDevice9* device)
{
    if (!m_initialized || !device)
    {
        return;
    }
    
    // Сохраняем устройство
    m_device = device;
    
    // ========================================================================
    // Шаг 1: Инициализируем ImGui при первом вызове
    // ========================================================================
    if (!m_imgui_initialized)
    {
        if (!InitializeImGui(device))
        {
            std::cerr << "[Overlay] Failed to initialize ImGui!\n";
            return;
        }
    }
    
    // ========================================================================
    // Шаг 2: Проверяем клавишу переключения overlay (F4)
    // ========================================================================
    CheckToggleKey();
    
    // ========================================================================
    // Шаг 3: Если overlay скрыт — пропускаем рендеринг
    // ========================================================================
    if (m_state == OverlayState::Hidden)
    {
        return;
    }
    
    // ========================================================================
    // Шаг 4: Начинаем новый кадр ImGui
    // ========================================================================
    BeginImGuiFrame();
    
    // ========================================================================
    // Шаг 5: Рендерим окна отладки
    // ========================================================================
    if (m_config.show_network_stats)
    {
        RenderNetworkStats();
    }
    
    if (m_config.show_dialog_stats)
    {
        RenderDialogStats();
    }
    
    if (m_config.show_plugin_status)
    {
        RenderPluginStatus();
    }
    
    if (m_config.show_packet_inspector)
    {
        RenderPacketInspector();
    }
    
    if (m_config.show_performance_graph)
    {
        RenderPerformanceGraph();
    }
    
    if (m_config.show_console)
    {
        RenderConsole();
    }
    
    // ========================================================================
    // Шаг 6: Завершаем кадр и рендерим ImGui поверх игры
    // ========================================================================
    EndImGuiFrame(device);
}

// ============================================================================
// D3D9 HOOK: Reset() — сброс устройства
// ============================================================================
long OverlayManager::OnReset(IDirect3DDevice9* device, void* params)
{
    if (!m_initialized || !m_imgui_initialized)
    {
        return Original_Reset ? Original_Reset(device, params) : D3D_OK;
    }
    
    // ========================================================================
    // Шаг 1: Инвалидируем устройства ImGui
    // ========================================================================
    // В реальном проекте:
    // ImGui_ImplDX9_InvalidateDeviceObjects();
    
    // ========================================================================
    // Шаг 2: Вызываем оригинальный Reset()
    // ========================================================================
    long result = Original_Reset ? Original_Reset(device, params) : D3D_OK;
    
    if (result == D3D_OK)
    {
        // ====================================================================
        // Шаг 3: Пересоздаём устройства ImGui
        // ====================================================================
        // В реальном проекте:
        // ImGui_ImplDX9_CreateDeviceObjects();
    }
    
    return result;
}

// ============================================================================
void OverlayManager::toggle()
{
    if (m_state == OverlayState::Hidden)
    {
        set_state(OverlayState::Visible);
    }
    else
    {
        set_state(OverlayState::Hidden);
    }
}

// ============================================================================
void OverlayManager::set_state(OverlayState new_state)
{
    OverlayState old_state = m_state;
    
    if (old_state == new_state)
    {
        return;
    }
    
    m_state = new_state;
    
    if (m_event_callback)
    {
        m_event_callback(old_state, new_state);
    }
    
    std::cout << "[Overlay] State changed: " 
              << static_cast<int>(old_state) << " -> " 
              << static_cast<int>(new_state) << "\n";
}

// ============================================================================
void OverlayManager::set_debug_window_visible(DebugWindowType type, bool visible)
{
    switch (type)
    {
    case DebugWindowType::NetworkStats:       m_config.show_network_stats = visible; break;
    case DebugWindowType::DialogStats:        m_config.show_dialog_stats = visible; break;
    case DebugWindowType::PluginStatus:       m_config.show_plugin_status = visible; break;
    case DebugWindowType::PacketInspector:    m_config.show_packet_inspector = visible; break;
    case DebugWindowType::PerformanceGraph:   m_config.show_performance_graph = visible; break;
    case DebugWindowType::Console:            m_config.show_console = visible; break;
    }
}

bool OverlayManager::is_debug_window_visible(DebugWindowType type) const
{
    switch (type)
    {
    case DebugWindowType::NetworkStats:       return m_config.show_network_stats;
    case DebugWindowType::DialogStats:        return m_config.show_dialog_stats;
    case DebugWindowType::PluginStatus:       return m_config.show_plugin_status;
    case DebugWindowType::PacketInspector:    return m_config.show_packet_inspector;
    case DebugWindowType::PerformanceGraph:   return m_config.show_performance_graph;
    case DebugWindowType::Console:            return m_config.show_console;
    }
    return false;
}

// ============================================================================
// ImGui ИНИЦИАЛИЗАЦИЯ
// ============================================================================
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

// ============================================================================
void OverlayManager::BeginImGuiFrame()
{
    if (!m_imgui_initialized) return;
    
    // В реальном проекте:
    // ImGui_ImplDX9_NewFrame();
    // ImGui_ImplWin32_NewFrame();
    // ImGui::NewFrame();
    
    // Обновляем статистику кадров
    m_frame_count++;
    
    auto now = std::chrono::steady_clock::now();
    float current_time = std::chrono::duration<float>(now.time_since_epoch()).count();
    
    if (current_time - m_last_fps_update_time >= 1.0f)
    {
        m_current_fps = static_cast<float>(m_frame_count) / (current_time - m_last_fps_update_time);
        m_frame_count = 0;
        m_last_fps_update_time = current_time;
        
        // Сохраняем FPS в историю
        m_fps_history[m_history_offset % 120] = m_current_fps;
        
        // Сохраняем пинг в историю
        auto& net = NexusNet::instance();
        m_ping_history[m_history_offset % 120] = static_cast<float>(net.ping());
        
        m_history_offset++;
    }
}

// ============================================================================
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

// ============================================================================
// ОКНО ОТЛАДКИ: Статистика сети
// ============================================================================
void OverlayManager::RenderNetworkStats()
{
    auto& net = NexusNet::instance();
    const auto& queue = net.packet_queue();
    
    // ========================================================================
    // В реальном проекте:
    // ImGui::SetNextWindowPos(m_config.network_stats_pos);
    // ImGui::SetNextWindowSize(m_config.network_stats_size);
    // 
    // if (ImGui::Begin("Network Stats", nullptr, ImGuiWindowFlags_NoCollapse))
    // {
    //     ImGui::Text("Connection State: %s", ...);
    //     ImGui::Text("Ping: %u ms", net.ping());
    //     ImGui::Text("Packet Loss: %.2f%%", net.packet_loss_percent());
    //     ImGui::Separator();
    //     ImGui::Text("Queue Stats:");
    //     ImGui::Text("  Enqueued: %zu", queue.total_enqueued());
    //     ImGui::Text("  Dequeued: %zu", queue.total_dequeued());
    //     ImGui::Text("  Dropped:  %zu", queue.dropped_count());
    //     ImGui::Text("  Current:  %zu", queue.size());
    //     ImGui::Separator();
    //     ImGui::Text("Packets Sent: %zu", net.packets_sent());
    //     ImGui::Text("Packets Received: %zu", net.packets_received());
    // }
    // ImGui::End();
    // ========================================================================
    
    // Заглушка для компиляции
}

// ============================================================================
// ОКНО ОТЛАДКИ: Статистика диалогов
// ============================================================================
void OverlayManager::RenderDialogStats()
{
    auto& dialogs = DialogManager::instance();
    
    // ========================================================================
    // В реальном проекте:
    // if (ImGui::Begin("Dialog Stats", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    // {
    //     ImGui::Text("State: %s", ...);
    //     
    //     if (dialogs.is_dialog_active())
    //     {
    //         auto dialog = dialogs.current_dialog();
    //         if (dialog)
    //         {
    //             ImGui::Text("Dialog ID: %u", dialog->id);
    //             ImGui::Text("Title: %s", dialog->title.c_str());
    //             ImGui::Text("Blocked Attempts: %u", dialog->local_close_attempts);
    //         }
    //     }
    //     else
    //     {
    //         ImGui::Text("No active dialog");
    //     }
    //     
    //     ImGui::Separator();
    //     ImGui::Text("Total Shown: %zu", dialogs.dialogs_shown_count());
    //     ImGui::Text("Blocked Closes: %zu", dialogs.blocked_close_count());
    //     ImGui::Text("Successful Responses: %zu", dialogs.successful_responses_count());
    //     ImGui::Text("Ack Timeouts: %zu", dialogs.ack_timeout_count());
    //     
    //     if (dialogs.is_awaiting_ack())
    //     {
    //         uint64_t timeout_ms = dialogs.time_until_ack_timeout_ms();
    //         ImGui::TextColored(ImVec4(1, 0.5, 0, 1), "Awaiting Ack: %llu ms", timeout_ms);
    //     }
    // }
    // ImGui::End();
    // ========================================================================
}

// ============================================================================
// ОКНО ОТЛАДКИ: Статус плагинов
// ============================================================================
void OverlayManager::RenderPluginStatus()
{
    // ========================================================================
    // В реальном проекте:
    // if (ImGui::Begin("Plugin Status", nullptr, ImGuiWindowFlags_NoCollapse))
    // {
    //     auto& plugins = PluginManager::instance();
    //     auto loaded_plugins = plugins.get_loaded_plugins();
    //     
    //     ImGui::Text("Loaded Plugins: %zu", loaded_plugins.size());
    //     ImGui::Separator();
    //     
    //     for (const auto& plugin : loaded_plugins)
    //     {
    //         bool is_allowed = plugin.is_allowed();
    //         
    //         if (!is_allowed)
    //         {
    //             ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.3, 0.3, 1));
    //         }
    //         
    //         ImGui::BulletText("%s (%s)", 
    //             plugin.name.c_str(), 
    //             plugin.filename.c_str());
    //         
    //         if (!is_allowed)
    //         {
    //             ImGui::SameLine();
    //             ImGui::TextColored(ImVec4(1, 0, 0, 1), "[BLOCKED]");
    //             ImGui::PopStyleColor();
    //         }
    //         
    //         if (!plugin.warning_message.empty())
    //         {
    //             ImGui::SameLine();
    //             ImGui::TextColored(ImVec4(1, 1, 0, 1), "[WARN] %s", 
    //                 plugin.warning_message.c_str());
    //         }
    //     }
    // }
    // ImGui::End();
    // ========================================================================
}

// ============================================================================
void OverlayManager::RenderPacketInspector()
{
    // Заглушка — в реальном проекте показывает raw пакеты
}

// ============================================================================
void OverlayManager::RenderPerformanceGraph()
{
    // ========================================================================
    // В реальном проекте:
    // if (ImGui::Begin("Performance", nullptr, ImGuiWindowFlags_NoCollapse))
    // {
    //     ImGui::Text("Current FPS: %.1f", m_current_fps);
    //     ImGui::PlotLines("FPS", m_fps_history.data(), 120, 
    //                      m_history_offset % 120, nullptr, 0, 120, ImVec2(300, 100));
    //     
    //     auto& net = NexusNet::instance();
    //     ImGui::Text("Current Ping: %u ms", net.ping());
    //     ImGui::PlotLines("Ping (ms)", m_ping_history.data(), 120, 
    //                      m_history_offset % 120, nullptr, 0, 500, ImVec2(300, 100));
    // }
    // ImGui::End();
    // ========================================================================
}

// ============================================================================
void OverlayManager::RenderConsole()
{
    // Заглушка — в реальном проекте консоль для логов
}

// ============================================================================
// ВНУТРЕННИЕ МЕТОДЫ
// ============================================================================
void OverlayManager::CheckToggleKey()
{
    // Проверяем нажатие клавиши переключения (F4 по умолчанию)
    if (GetAsyncKeyState(m_config.toggle_key) & 1)
    {
        toggle();
    }
}

bool OverlayManager::LoadFont(const FontConfig& config)
{
    // В реальном проекте:
    // ImGuiIO& io = ImGui::GetIO();
    // if (!config.font_path.empty())
    // {
    //     return io.Fonts->AddFontFromFileTTF(
    //         config.font_path.c_str(),
    //         config.font_size,
    //         nullptr,
    //         config.glyph_ranges
    //     ) != nullptr;
    // }
    // return false;
    return true;
}

void OverlayManager::SetupCyrillicGlyphRanges()
{
    // В реальном проекте настраиваем диапазоны символов для кириллицы
    // static const ImWchar cyrillic_ranges[] = {
    //     0x0400, 0x04FF,  // Cyrillic
    //     0x0500, 0x052F,  // Cyrillic Supplement
    //     0x2DE0, 0x2DFF,  // Cyrillic Extended-A
    //     0xA640, 0xA69F,  // Cyrillic Extended-B
    //     0
    // };
}

// ============================================================================
// ГЛОБАЛЬНЫЕ HOOK ФУНКЦИИ (для MinHook)
// ============================================================================

long __fastcall overlay::Hooked_Present(
    IDirect3DDevice9* device, 
    void* edx,
    void* pSourceRect, 
    void* pDestRect, 
    void* hDestWindowOverride, 
    void* pDirtyRegion)
{
    // ========================================================================
    // ЭТА ФУНКЦИЯ ВЫЗЫВАЕТСЯ КАЖДЫЙ КАДР
    // 
    // Логика:
    // 1. Выполняем наш код (ImGui overlay)
    // 2. Вызываем оригинальный Present()
    // ========================================================================
    
    // Выполняем наш overlay код
    OverlayManager::instance().OnPresent(device);
    
    // Вызываем оригинальный Present()
    if (Original_Present)
    {
        return Original_Present(device, pSourceRect, pDestRect, hDestWindowOverride, pDirtyRegion);
    }
    
    return D3D_OK;
}

long __fastcall overlay::Hooked_Reset(IDirect3DDevice9* device, void* edx, void* pPresentationParameters)
{
    // ========================================================================
    // ЭТА ФУНКЦИЯ ВЫЗЫВАЕТСЯ ПРИ СБРОСЕ D3D9 УСТРОЙСТВА
    // 
    // Логика:
    // 1. Инвалидируем ImGui устройства
    // 2. Вызываем оригинальный Reset()
    // 3. Пересоздаём ImGui устройства
    // ========================================================================
    
    return OverlayManager::instance().OnReset(device, pPresentationParameters);
}
