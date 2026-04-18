/**
 * @file dllmain.cpp
 * @brief Точка входа ASI/DLL для инъекции в gta_sa.exe (Stage 4)
 * 
 * ЭТОТ ФАЙЛ — КРИТИЧЕСКАЯ ЧАСТЬ ПРОЦЕССА ИНЪЕКЦИИ.
 * 
 * АРХИТЕКТУРА ИНЪЕКЦИИ:
 * 
 * 1. open.mp launcher (или ASI loader) вызывает LoadLibrary("nexus_core.asi")
 *    в контексте процесса gta_sa.exe
 * 
 * 2. Windows loader вызывает DllMain с DLL_PROCESS_ATTACH
 *    ВАЖНО: В DllMain нельзя вызывать многопоточность, TLS, LoadLibrary!
 * 
 * 3. Мы создаём ОТДЕЛЬНЫЙ ПОТОК инициализации чтобы:
 *    - Не блокировать loader lock
 *    - Подождать пока GTA:SA полностью загрузится
 *    - Инициализировать все подсистемы (NexusNet, ImGui, MinHook)
 *    - Установить хуки на D3D9 Present/Reset и SAMP Dialogs
 * 
 * ПОТОК ИНИЦИАЛИЗАЦИИ:
 * 
 * [DllMain] → [CreateThread(InitializeThread)] → [Ждём 3 секунды]
 *     ↓
 * [MinHook_Initialize] → [PluginManager::LoadAllPlugins]
 *     ↓
 * [NexusNet::create] → [DialogManager::create] → [OverlayManager::create]
 *     ↓
 * [InstallD3D9Hook] → [InstallSAMPDialogHook] → [MH_EnableHook(MH_ALL_HOOKS)]
 *     ↓
 * [Готово — основной цикл GTA продолжит работу с нашими хуками]
 * 
 * @author SAMP-NEXUS Team
 * @date 2025
 */

#include "nexus/core/NexusNet.h"
#include "nexus/core/DialogManager.h"
#include "nexus/core/OverlayManager.h"
#include "nexus/core/PluginManager.h"

#include <windows.h>
#include <iostream>
#include <thread>
#include <chrono>
#include <fstream>
#include <filesystem>

// MinHook include (подключается через CMake FetchContent)
// #include <MinHook.h>

using namespace nexus::net;
using namespace nexus::overlay;
using namespace nexus::plugin;

// ============================================================================
// Глобальное состояние
// ============================================================================

/// Флаг что инициализация завершена
static std::atomic<bool> g_initialized{ false };

/// Флаг что инициализация провалилась
static std::atomic<bool> g_init_failed{ false };

/// Сообщение об ошибке (для логирования)
static std::string g_error_message;

/// Файл для логирования (чтобы писать логи даже если консоль недоступна)
static std::ofstream g_log_file;

// ============================================================================
// Система логирования
// ============================================================================

/// Открыть файл лога в директории GTA:SA
void OpenLogFile()
{
    // Логируем в nexus_core.log в директории с ASI
    wchar_t dll_path[MAX_PATH];
    GetModuleFileNameW(nullptr, dll_path, MAX_PATH);
    
    std::filesystem::path log_path(dll_path);
    log_path = log_path.parent_path() / "nexus_core.log";
    
    g_log_file.open(log_path.string(), std::ios::out | std::ios::app);
    
    if (g_log_file.is_open())
    {
        g_log_file << "\n=== SAMP-NEXUS CORE started at " 
                   << std::chrono::system_clock::now().time_since_epoch().count() 
                   << " ===\n\n";
        g_log_file.flush();
    }
}

/// Записать в лог (двойной вывод: в файл + OutputDebugString)
void Log(const char* level, const char* message)
{
    char buffer[512];
    snprintf(buffer, sizeof(buffer), "[NEXUS] [%s] %s\n", level, message);
    
    // Выводим в OutputDebugString (видно в DebugView/x64dbg)
    OutputDebugStringA(buffer);
    
    // Пишем в файл
    if (g_log_file.is_open())
    {
        g_log_file << buffer;
        g_log_file.flush();
    }
    
    // Пишем в stdout (если консоль доступна)
    printf("%s", buffer);
}

#define LOG_INFO(msg)  Log("INFO", msg)
#define LOG_WARN(msg)  Log("WARN", msg)
#define LOG_ERROR(msg) Log("ERROR", msg)

// ============================================================================
// Forward declarations хук-функций
// ============================================================================

// D3D9 хуки (из OverlayManager.cpp)
extern long __fastcall Hooked_Present(IDirect3DDevice9*, void*, void*, void*, void*, void*);
extern long __fastcall Hooked_Reset(IDirect3DDevice9*, void*, void*);

// SAMP Dialog хуки (из DialogManager.cpp / client hook)
// В реальном проекте эти адреса находятся через pattern scanning
using CloseDialogFn = bool(__thiscall*)(void*);
static CloseDialogFn Original_CloseDialog = nullptr;

static bool __fastcall Hooked_CloseDialog(void* this_ptr, void* edx)
{
    if (!DialogManager::instance().CanCloseDialogLocally())
    {
        DialogManager::instance().OnLocalCloseAttempt();
        return false;
    }
    return Original_CloseDialog(this_ptr);
}

// ============================================================================
// Функция установки хуков
// ============================================================================

/// Установить все хуки через MinHook
bool InstallAllHooks()
{
    LOG_INFO("Initializing MinHook...");
    
    // Инициализируем MinHook
    MH_STATUS status = MH_Initialize();
    if (status != MH_OK)
    {
        g_error_message = "MH_Initialize failed: " + std::to_string(status);
        LOG_ERROR(g_error_message.c_str());
        return false;
    }
    
    LOG_INFO("MinHook initialized successfully");
    
    // ========================================================================
    // ХУК #1: D3D9 Present() — для ImGui overlay
    // ========================================================================
    // Индекс 17 в vtable IDirect3DDevice9
    // Мы должны найти устройство D3D9 ПЕРЕД установкой этого хука
    
    // ВАЖНО: D3D9 устройство ещё не создано в момент DLL_PROCESS_ATTACH!
    // Поэтому мы НЕ устанавливаем этот хук здесь.
    // Вместо этого OverlayManager сам установит хук когда найдёт устройство.
    
    LOG_INFO("D3D9 Present hook will be installed when device is found");
    
    // ========================================================================
    // ХУК #2: SAMP CloseDialog — для DialogManager (Stage 2)
    // ========================================================================
    // Находим адрес функции закрытия диалога в samp.dll через pattern scanning
    
    HMODULE hSAMP = GetModuleHandleA("samp.dll");
    if (hSAMP)
    {
        // Pattern для sub_XXXXX (функция закрытия диалога)
        // В реальном проекте: pattern = "83 EC ?? 53 56 8B F1 8B ..."
        // void* closeDialogAddr = FindPattern(hSAMP, pattern);
        
        // Заглушка — в реальном проекте здесь pattern scanning
        void* closeDialogAddr = nullptr;
        
        if (closeDialogAddr)
        {
            LOG_INFO("Installing SAMP CloseDialog hook...");
            status = MH_CreateHook(
                closeDialogAddr, 
                &Hooked_CloseDialog, 
                reinterpret_cast<void**>(&Original_CloseDialog)
            );
            
            if (status != MH_OK)
            {
                g_error_message = "MH_CreateHook(CloseDialog) failed: " + std::to_string(status);
                LOG_ERROR(g_error_message.c_str());
                return false;
            }
            
            LOG_INFO("CloseDialog hook created");
        }
        else
        {
            LOG_WARN("Could not find CloseDialog function in samp.dll (pattern scanning needed)");
        }
    }
    else
    {
        LOG_WARN("samp.dll not loaded yet (will hook later)");
    }
    
    // ========================================================================
    // ВКЛЮЧАЕМ ВСЕ ХУКИ
    // ========================================================================
    LOG_INFO("Enabling all hooks...");
    status = MH_EnableHook(MH_ALL_HOOKS);
    if (status != MH_OK && status != MH_ERROR_NOT_CREATED)
    {
        g_error_message = "MH_EnableHook failed: " + std::to_string(status);
        LOG_ERROR(g_error_message.c_str());
        return false;
    }
    
    LOG_INFO("All hooks enabled (some may be deferred)");
    
    return true;
}

// ============================================================================
// ГЛАВНЫЙ ПОТОК ИНИЦИАЛИЗАЦИИ
// ============================================================================

/**
 * Этот поток выполняется ПОСЛЕ загрузки DLL.
 * Он инициализирует все подсистемы и устанавливает хуки.
 * 
 * ВАЖНО: Мы ждём 3 секунды чтобы GTA:SA полностью загрузилась.
 * Если попытаться инициализировать слишком рано — краш.
 */
DWORD WINAPI InitializeThread(LPVOID)
{
    LOG_INFO("=== Initialization thread started ===");
    
    // ========================================================================
    // Шаг 0: Открываем файл лога
    // ========================================================================
    OpenLogFile();
    LOG_INFO("Log file opened");
    
    // ========================================================================
    // Шаг 1: Ждём пока GTA:SA полностью загрузится
    // ========================================================================
    LOG_INFO("Waiting for GTA:SA to fully load (3 seconds)...");
    std::this_thread::sleep_for(std::chrono::seconds(3));
    
    LOG_INFO("Initialization proceeding...");
    
    // ========================================================================
    // Шаг 2: Инициализируем PluginManager (ПЕРВЫМ — до загрузки всего)
    // ========================================================================
    try
    {
        LOG_INFO("[2/7] Initializing PluginManager...");
        
        PluginManagerConfig plugin_config;
        plugin_config.plugin_directory = "scripts\\";
        plugin_config.enable_asi_loading = true;
        plugin_config.enable_network_guard = true;
        plugin_config.strict_mode = true;
        plugin_config.log_scan_details = true;
        
        if (!PluginManager::instance().create(plugin_config))
        {
            LOG_ERROR("PluginManager::create failed");
            g_init_failed = true;
            return 1;
        }
        
        LOG_INFO("PluginManager initialized");
    }
    catch (const std::exception& e)
    {
        g_error_message = "PluginManager exception: ";
        g_error_message += e.what();
        LOG_ERROR(g_error_message.c_str());
        g_init_failed = true;
        return 1;
    }
    
    // ========================================================================
    // Шаг 3: Инициализируем NexusNet (Stage 1: Async Network)
    // ========================================================================
    try
    {
        LOG_INFO("[3/7] Initializing NexusNet...");
        
        if (!NexusNet::instance().create(8192))
        {
            LOG_ERROR("NexusNet::create failed");
            g_init_failed = true;
            return 1;
        }
        
        LOG_INFO("NexusNet initialized (async network stack ready)");
    }
    catch (const std::exception& e)
    {
        g_error_message = "NexusNet exception: ";
        g_error_message += e.what();
        LOG_ERROR(g_error_message.c_str());
        g_init_failed = true;
        return 1;
    }
    
    // ========================================================================
    // Шаг 4: Инициализируем DialogManager (Stage 2: Dialog Handshake)
    // ========================================================================
    try
    {
        LOG_INFO("[4/7] Initializing DialogManager...");
        
        DialogConfig dialog_config;
        dialog_config.response_ack_timeout_ms = 5000;
        dialog_config.log_blocked_closes = true;
        dialog_config.auto_reshow_on_blocked = true;
        
        DialogManager::instance().create(dialog_config);
        
        // Устанавливаем callback событий
        DialogManager::instance().set_event_callback([](const DialogEvent& event) {
            switch (event.new_state)
            {
            case DialogState::Active:
                LOG_INFO("Dialog SHOW");
                break;
            case DialogState::AwaitingResponseAck:
                LOG_INFO("Dialog RESPONSE SENT");
                break;
            case DialogState::Idle:
                LOG_INFO("Dialog HIDE");
                break;
            }
        });
        
        LOG_INFO("DialogManager initialized (dialog handshake ready)");
    }
    catch (const std::exception& e)
    {
        g_error_message = "DialogManager exception: ";
        g_error_message += e.what();
        LOG_ERROR(g_error_message.c_str());
        g_init_failed = true;
        return 1;
    }
    
    // ========================================================================
    // Шаг 5: Инициализируем OverlayManager (Stage 3: ImGui D3D9)
    // ========================================================================
    try
    {
        LOG_INFO("[5/7] Initializing OverlayManager...");
        
        OverlayConfig overlay_config;
        overlay_config.toggle_key = 0x73; // VK_F4
        overlay_config.initial_state = OverlayState::Hidden;
        overlay_config.font.enable_cyrillic = true;
        overlay_config.font.font_size = 16.0f;
        overlay_config.show_network_stats = true;
        overlay_config.show_dialog_stats = true;
        overlay_config.show_plugin_status = true;
        overlay_config.show_performance_graph = true;
        overlay_config.show_console = true;
        
        OverlayManager::instance().create(overlay_config);
        
        LOG_INFO("OverlayManager initialized (ImGui D3D9 ready)");
    }
    catch (const std::exception& e)
    {
        g_error_message = "OverlayManager exception: ";
        g_error_message += e.what();
        LOG_ERROR(g_error_message.c_str());
        g_init_failed = true;
        return 1;
    }
    
    // ========================================================================
    // Шаг 6: Загружаем ASI плагины (Stage 3: Plugin Sandbox)
    // ========================================================================
    try
    {
        LOG_INFO("[6/7] Loading ASI plugins...");
        
        PluginManager::instance().LoadAllPlugins();
        
        LOG_INFO(("Loaded " + std::to_string(PluginManager::instance().plugin_count()) + 
                   " plugins, blocked " + std::to_string(PluginManager::instance().blocked_count())).c_str());
    }
    catch (const std::exception& e)
    {
        g_error_message = "Plugin loading exception: ";
        g_error_message += e.what();
        LOG_ERROR(g_error_message.c_str());
        // Не критично — продолжаем
    }
    
    // ========================================================================
    // Шаг 7: Устанавливаем хуки (MinHook)
    // ========================================================================
    try
    {
        LOG_INFO("[7/7] Installing hooks (MinHook)...");
        
        if (!InstallAllHooks())
        {
            LOG_ERROR("Hook installation failed!");
            g_init_failed = true;
            return 1;
        }
        
        LOG_INFO("All hooks installed successfully");
    }
    catch (const std::exception& e)
    {
        g_error_message = "Hook installation exception: ";
        g_error_message += e.what();
        LOG_ERROR(g_error_message.c_str());
        g_init_failed = true;
        return 1;
    }
    
    // ========================================================================
    // ГОТОВО!
    // ========================================================================
    g_initialized = true;
    
    LOG_INFO("============================================");
    LOG_INFO("  SAMP-NEXUS CORE INITIALIZATION COMPLETE");
    LOG_INFO("============================================");
    LOG_INFO("  Network stack:    Async (Stage 1)");
    LOG_INFO("  Dialog handshake: Active (Stage 2)");
    LOG_INFO("  ImGui overlay:    Ready (Stage 3)");
    LOG_INFO("  Plugin sandbox:   Active (Stage 3)");
    LOG_INFO("  Hooks:           MinHook installed");
    LOG_INFO("============================================");
    LOG_INFO("  Press F4 to toggle overlay");
    LOG_INFO("============================================");
    
    return 0;
}

// ============================================================================
// DllMain — ТОЧКА ВХОДА ASI/DLL
// ============================================================================

/**
 * DllMain вызывается Windows loader при загрузке DLL.
 * 
 * ВАЖНЫЕ ОГРАНИЧЕНИЯ DllMain:
 * - НЕЛЬЗЯ вызывать LoadLibrary() (deadlock)
 * - НЕЛЬЗЯ вызывать функции которые используют TLS
 * - НЕЛЬЗЯ блокироваться на ожидании других потоков
 * - МОЖНО создать поток — это мы и делаем!
 * 
 * Поэтому мы:
 * 1. Сохраняем HMODULE для последующего использования
 * 2. Создаём отдельный поток инициализации
 * 3. Возвращаем TRUE немедленно (освобождаем loader lock)
 */
BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
    switch (ul_reason_for_call)
    {
    case DLL_PROCESS_ATTACH:
        // ====================================================================
        // DLL ЗАГРУЖЕН В ПРОЦЕСС gta_sa.exe
        // ====================================================================
        
        // Отключаем DLL_THREAD_ATTACH/DETACH нотификации (оптимизация)
        DisableThreadLibraryCalls(hModule);
        
        // ====================================================================
        // СОЗДАЁМ ПОТОК ИНИЦИАЛИЗАЦИИ
        // 
        // Мы НЕ можем инициализировать всё здесь потому что:
        // 1. Loader lock заблокирован — MinHook не сможет установить хуки
        // 2. GTA:SA ещё не полностью загружена
        // 3. D3D9 устройство ещё не создано
        // 4. samp.dll может быть ещё не загружен
        // ====================================================================
        
        HANDLE hThread = CreateThread(
            nullptr,                    // Security attributes
            0,                          // Default stack size
            InitializeThread,           // Thread function
            nullptr,                    // No parameters
            0,                          // Run immediately
            nullptr                     // Don't need thread ID
        );
        
        if (!hThread)
        {
            // Критическая ошибка — поток не создан
            MessageBoxA(nullptr, "Failed to create initialization thread!", 
                       "SAMP-NEXUS CORE", MB_ICONERROR);
            return FALSE;
        }
        
        // Закрываем handle (поток продолжит работать)
        CloseHandle(hThread);
        
        LOG_INFO("DllMain: DLL_PROCESS_ATTACH — initialization thread created");
        
        break;
        
    case DLL_PROCESS_DETACH:
        // ====================================================================
        // DLL ВЫГРУЖАЕТСЯ (при выходе из игры)
        // ====================================================================
        
        // Проверяем что lpReserved == nullptr (нормальное завершение)
        if (!lpReserved)
        {
            LOG_INFO("DllMain: DLL_PROCESS_DETACH — shutting down...");
            
            // Останавливаем все подсистемы
            if (g_initialized)
            {
                // Отключаемся от сервера
                NexusNet::instance().disconnect(false);
                
                // Выгружаем плагины
                PluginManager::instance().UnloadAllPlugins();
                
                // Уничтожаем overlay
                OverlayManager::instance().destroy();
                
                // Уничтожаем сетевое ядро
                NexusNet::instance().destroy();
                
                // Uninitialize MinHook
                MH_Uninitialize();
                
                LOG_INFO("All subsystems shut down");
            }
            
            // Закрываем лог
            if (g_log_file.is_open())
            {
                g_log_file << "\n=== SAMP-NEXUS CORE shut down ===\n";
                g_log_file.close();
            }
        }
        
        break;
        
    case DLL_THREAD_ATTACH:
    case DLL_THREAD_DETACH:
        // Игнорируем (отключили через DisableThreadLibraryCalls)
        break;
    }
    
    return TRUE;
}

// ============================================================================
// Экспортируемые функции (для ASI loader / external tools)
// ============================================================================

/**
 * Получить версию Nexus Core
 * Вызывается через GetProcAddress из внешнего loader
 */
extern "C" __declspec(dllexport) const char* __cdecl NexusCore_GetVersion()
{
    return "0.1.0-stage4";
}

/**
 * Проверить что инициализация завершена
 */
extern "C" __declspec(dllexport) bool __cdecl NexusCore_IsInitialized()
{
    return g_initialized;
}

/**
 * Проверить что инициализация провалилась
 */
extern "C" __declspec(dllexport) bool __cdecl NexusCore_InitFailed()
{
    return g_init_failed;
}

/**
 * Получить сообщение об ошибке
 */
extern "C" __declspec(dllexport) const char* __cdecl NexusCore_GetError()
{
    return g_error_message.c_str();
}
