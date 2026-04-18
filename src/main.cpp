/**
 * @file main.cpp
 * @brief Полный пример SAMP-NEXUS CORE (Stage 1-3)
 * 
 * Этот файл демонстрирует полный рабочий цикл:
 * 
 * Stage 1: Async Network
 *   - NexusNet::create() — инициализация сетевого ядра
 *   - NexusNet::connect() — подключение к серверу
 *   - ProcessPackets() — обработка пакетов каждый кадр
 * 
 * Stage 2: Dialog Handshake
 *   - DialogManager — State Machine для диалогов
 *   - Hooked_CloseDialog — блокировка локальных закрытий
 *   - UpdateDialogs() — проверка таймаутов
 * 
 * Stage 3: ImGui Overlay + Plugin Sandbox
 *   - OverlayManager — ImGui поверх GTA:SA (D3D9 hook)
 *   - PluginManager — ASI loader с NetworkHookGuard
 *   - Debug windows — статистика сети, диалогов, плагинов
 * 
 * В реальном проекте этот код будет интегрирован в open.mp client
 */

#include "nexus/core/NexusNet.h"
#include "nexus/core/DialogManager.h"
#include "nexus/core/OverlayManager.h"
#include "nexus/core/PluginManager.h"

#include <iostream>
#include <thread>
#include <chrono>
#include <atomic>

using namespace nexus::net;
using namespace nexus::overlay;
using namespace nexus::plugin;

// ============================================================================
// Глобальный флаг для остановки
// ============================================================================
static std::atomic<bool> g_running{ true };

// ============================================================================
// STAGE 2: ХУК ЗАКРЫТИЯ ДИАЛОГА — Блокировка локальных событий
// ============================================================================
bool __fastcall Hooked_CloseDialog(void* this_ptr, void* edx)
{
    if (!DialogManager::instance().CanCloseDialogLocally())
    {
        // ЗАБЛОКИРОВАНО! Микро-падение или ESC пытается закрыть диалог
        DialogManager::instance().OnLocalCloseAttempt();
        return false; // НЕ ЗАКРЫВАЕМ!
    }
    
    // Разрешаем оригинальное закрытие
    std::cout << "[Hook] CloseDialog allowed (no active dialog)\n";
    return true;
}

// ============================================================================
// STAGE 2: ХУК НАЖАТИЯ КНОПКИ В ДИАЛОГЕ
// ============================================================================
void __fastcall Hooked_DialogButtonClicked(void* this_ptr, void* edx, int button_id)
{
    DialogButton button = (button_id == 1) ? DialogButton::Left : DialogButton::Right;
    
    if (!DialogManager::instance().OnPlayerResponse(button))
    {
        std::cerr << "[Hook] Failed to send dialog response!\n";
    }
}

// ============================================================================
// STAGE 3: CALLBACK событий ImGui overlay
// ============================================================================
void OnOverlayEvent(OverlayState old_state, OverlayState new_state)
{
    std::cout << "[Overlay] State changed: " 
              << static_cast<int>(old_state) << " -> " 
              << static_cast<int>(new_state) << "\n";
    
    if (new_state == OverlayState::Visible)
    {
        std::cout << "  -> ImGui overlay visible (press F4 to hide)\n";
    }
}

// ============================================================================
// STAGE 3: CALLBACK проверки плагинов (кастомная логика)
// ============================================================================
PluginCheckResult OnPluginCheck(const PluginInfo& info)
{
    // Кастомная логика проверки
    // Например: блокировать все плагины с "cheat" в имени
    
    std::string name_lower = info.filename;
    std::transform(name_lower.begin(), name_lower.end(), name_lower.begin(), ::tolower);
    
    if (name_lower.find("cheat") != std::string::npos)
    {
        std::cout << "[PluginCheck] BLOCKED (contains 'cheat'): " << info.filename << "\n";
        return PluginCheckResult::Blocked;
    }
    
    return PluginCheckResult::Allowed;
}

// ============================================================================
// STAGE 3: CALLBACK событий диалога (для ImGui)
// ============================================================================
void OnDialogEvent(const DialogEvent& event)
{
    switch (event.new_state)
    {
    case DialogState::Active:
        std::cout << "[Dialog] SHOW: ID=" << event.dialog->id
                  << ", Title='" << event.dialog->title << "'\n";
        break;
        
    case DialogState::AwaitingResponseAck:
        std::cout << "[Dialog] RESPONSE SENT: ID=" << event.dialog->id << "\n";
        break;
        
    case DialogState::Idle:
        std::cout << "[Dialog] HIDE: reason=" << static_cast<int>(event.reason) << "\n";
        break;
    }
}

// ============================================================================
int main()
{
    std::cout << "=====================================================\n";
    std::cout << "  SAMP-NEXUS CORE — Full Example (Stage 1-3)\n";
    std::cout << "=====================================================\n\n";
    
    // ========================================================================
    // ЭТАП 0: Инициализация PluginManager (ПЕРЕД загрузкой всего)
    // ========================================================================
    std::cout << "[Init] Stage 3: PluginManager + NetworkHookGuard\n";
    
    PluginManagerConfig plugin_config;
    plugin_config.plugin_directory = "scripts\\";
    plugin_config.enable_asi_loading = true;
    plugin_config.enable_network_guard = true;
    plugin_config.strict_mode = true;
    
    // Whitelist — разрешённые плагины (даже если имеют сетевые импорты)
    plugin_config.plugin_whitelist = {
        "trusted_network_plugin.asi"  // Пример доверенного плагина
    };
    
    // Blacklist — заблокированные плагины
    plugin_config.plugin_blacklist = {
        "known_cheat.asi",
        "malicious_hook.asi"
    };
    
    auto& plugins = PluginManager::instance();
    plugins.create(plugin_config);
    plugins.set_check_callback(OnPluginCheck);
    
    std::cout << "\n";
    
    // ========================================================================
    // ЭТАП 1: Инициализация NexusNet (Stage 1: Async Network)
    // ========================================================================
    std::cout << "[Init] Stage 1: NexusNet Async Network\n";
    
    auto& net = NexusNet::instance();
    
    if (!net.create(8192))
    {
        std::cerr << "[Main] Failed to initialize NexusNet!\n";
        return 1;
    }
    
    std::cout << "[Main] NexusNet initialized\n";
    
    // ========================================================================
    // ЭТАП 2: Инициализация DialogManager (Stage 2: Dialog Handshake)
    // ========================================================================
    std::cout << "[Init] Stage 2: DialogManager State Machine\n";
    
    DialogManager::instance().set_event_callback(OnDialogEvent);
    
    std::cout << "[Main] DialogManager initialized\n";
    
    // ========================================================================
    // ЭТАП 3: Инициализация OverlayManager (Stage 3: ImGui Overlay)
    // ========================================================================
    std::cout << "[Init] Stage 3: OverlayManager (ImGui D3D9)\n";
    
    OverlayConfig overlay_config;
    overlay_config.toggle_key = 0x73; // VK_F4
    overlay_config.initial_state = OverlayState::Hidden;
    overlay_config.font.enable_cyrillic = true;
    overlay_config.font.font_size = 16.0f;
    overlay_config.show_network_stats = true;
    overlay_config.show_dialog_stats = true;
    overlay_config.show_plugin_status = true;
    overlay_config.show_performance_graph = true;
    overlay_config.show_packet_inspector = false;
    overlay_config.show_console = true;
    
    auto& overlay = OverlayManager::instance();
    overlay.create(overlay_config);
    overlay.set_event_callback(OnOverlayEvent);
    
    std::cout << "[Main] OverlayManager initialized\n";
    
    // ========================================================================
    // ЭТАП 4: Загрузка ASI плагинов (Stage 3: Plugin Sandbox)
    // ========================================================================
    std::cout << "\n[Init] Loading ASI plugins...\n";
    
    plugins.LoadAllPlugins();
    
    std::cout << "[Main] Loaded " << plugins.plugin_count() << " plugins\n";
    std::cout << "[Main] Blocked " << plugins.blocked_count() << " plugins\n";
    std::cout << "[Main] Hook attempts: " << plugins.hook_guard().hook_attempts() << "\n";
    
    std::cout << "\n";
    
    // ========================================================================
    // ЭТАП 5: Подключение к серверу
    // ========================================================================
    ServerInfo server;
    server.address = "127.0.0.1";
    server.port = 7777;
    server.nickname = "NexusPlayer";
    server.version = 0x037R5; // SAMP 0.3.7 R5
    
    std::cout << "[Main] Connecting to " << server.address_string() << "...\n";
    
    if (!net.connect(server))
    {
        std::cerr << "[Main] Failed to start connection!\n";
        return 1;
    }
    
    // ========================================================================
    // ЭТАП 6: Установка хуков (Stage 2: Dialog + Stage 3: D3D9)
    // ========================================================================
    std::cout << "\n[Main] Installing hooks...\n";
    
    // Stage 2: Хуки диалогов
    // MH_CreateHook(sub_CloseDialog, &Hooked_CloseDialog, ...)
    // MH_CreateHook(sub_DialogButtonClicked, &Hooked_DialogButtonClicked, ...)
    
    // Stage 3: D3D9 vtable hook
    // Находим IDirect3DDevice9::Present в vtable (index 17)
    // Заменяем на Hooked_Present через MinHook
    
    std::cout << "[Main] Hooks installed (simulated)\n";
    
    // ========================================================================
    // ГЛАВНЫЙ ИГРОВОЙ ЦИКЛ
    // ========================================================================
    std::cout << "\n[Main] Entering main loop...\n";
    std::cout << "Press Ctrl+C to exit\n\n";
    
    uint64_t frame_count = 0;
    auto last_stats_time = std::chrono::steady_clock::now();
    
    while (g_running.load())
    {
        // ====================================================================
        // КЛЮЧЕВОЙ ВЫЗОВ #1: Обрабатываем входящие пакеты (Stage 1)
        // ====================================================================
        size_t processed = net.ProcessPackets();
        
        // ====================================================================
        // КЛЮЧЕВОЙ ВЫЗОВ #2: Обновляем состояние диалогов (Stage 2)
        // ====================================================================
        net.UpdateDialogs();
        
        // ====================================================================
        // КЛЮЧЕВОЙ ВЫЗОВ #3: Проверка целостности vtable RakPeer (Stage 3)
        // Вызывается каждые 100 кадров
        // ====================================================================
        if (frame_count % 100 == 0)
        {
            if (!plugins.hook_guard().VerifyRakPeerVTable())
            {
                std::cerr << "[Main] CRITICAL: RakPeer vtable tampered!\n";
            }
        }
        
        // ====================================================================
        // Имитация игрового цикла
        // ====================================================================
        frame_count++;
        
        // Статистика каждую секунду
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - last_stats_time);
        
        if (elapsed.count() >= 1)
        {
            std::cout << "[Stats] Frame: " << frame_count
                      << " | Packets: " << processed
                      << " | Queue: " << net.packet_queue().size()
                      << " | Ping: " << net.ping() << "ms"
                      << " | Dialogs: " << DialogManager::instance().dialogs_shown_count()
                      << " | Blocked: " << DialogManager::instance().blocked_close_count()
                      << " | Plugins: " << plugins.plugin_count()
                      << " | Hook attempts: " << plugins.hook_guard().hook_attempts()
                      << "\n";
            
            frame_count = 0;
            last_stats_time = now;
        }
        
        // Ограничиваем до ~60 FPS
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    
    // ========================================================================
    // ВЫХОД: Отключаемся и чистим ресурсы
    // ========================================================================
    std::cout << "\n[Main] Shutting down...\n";
    
    // Отключаемся от сервера
    net.disconnect(true);
    
    // Выгружаем плагины
    plugins.UnloadAllPlugins();
    
    // Уничтожаем overlay
    overlay.destroy();
    
    // Уничтожаем сетевое ядро
    net.destroy();
    
    std::cout << "\n=====================================================\n";
    std::cout << "  Final Statistics\n";
    std::cout << "=====================================================\n";
    std::cout << "  Dialogs shown:        " << DialogManager::instance().dialogs_shown_count() << "\n";
    std::cout << "  Blocked closes:       " << DialogManager::instance().blocked_close_count() << "\n";
    std::cout << "  Successful responses: " << DialogManager::instance().successful_responses_count() << "\n";
    std::cout << "  Ack timeouts:         " << DialogManager::instance().ack_timeout_count() << "\n";
    std::cout << "  Plugins loaded:       " << plugins.plugin_count() << "\n";
    std::cout << "  Plugins blocked:      " << plugins.blocked_count() << "\n";
    std::cout << "  Hook attempts:        " << plugins.hook_guard().hook_attempts() << "\n";
    std::cout << "=====================================================\n";
    std::cout << "\n[Main] Shutdown complete. Goodbye!\n";
    
    return 0;
}
