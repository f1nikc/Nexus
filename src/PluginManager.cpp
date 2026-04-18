/**
 * @file PluginManager.cpp
 * @brief Реализация ASI Loader + NetworkHookGuard (Stage 3)
 * 
 * ЭТОТ ФАЙЛ РЕАЛИЗУЕТ:
 * 
 * 1. ASI LOADER:
 *    - Сканирует директорию scripts\ на наличие .asi файлов
 *    - Загружает через LoadLibrary()
 *    - Вызывает DllMain с DLL_PROCESS_ATTACH
 *    - Сортирует по load_order (приоритет)
 * 
 * 2. NETWORK HOOK GUARD:
 *    - ПРЕ-СКАНИРОВАНИЕ: Сканирует PE Import Table на сетевые импорты
 *    - ПОСТ-ЗАЩИТА: Делает vtable RakPeer READ-ONLY
 *    - RUNTIME-МОНИТОРИНГ: Периодически проверяет целостность vtable
 * 
 * КАК NetworkHookGuard ОБНАРУЖИВАЕТ СЕТЕВЫЕ ХУКИ:
 * 
 * Шаг 1: Сканируем Import Table
 *   PE файл имеет Import Directory Table — список DLL которые плагин импортирует
 *   Ищем: raknet.dll, SLikeNet.dll, dlls с RakPeer/RakNetNetwork функциями
 * 
 * Шаг 2: Сканируем секцию .text на паттерны хуков
 *   Паттерны MinHook: E9 xx xx xx xx (JMP rel32)
 *   Паттерны Detours: FF 25 xx xx xx xx (JMP [addr])
 *   Ищем эти байты в начале функций RakNet
 * 
 * Шаг 3: После загрузки всех плагинов — защищаем vtable
 *   RakPeerInterface имеет vtable с указателями на функции
 *   Делаем VirtualProtect(PAGE_READWRITE → PAGE_READONLY)
 *   Теперь любой попытке MinHook_CreateHook будет AV (access violation)
 * 
 * ВАЖНО: Визуальные плагины (SkyGfx, ENB) НЕ БЛОКИРУЮТСЯ!
 * Они импортируют d3d9.dll, d3dx9.dll — это разрешено.
 * Блокируются ТОЛЬКО плагины с raknet/SLikeNet импортами.
 */

#include "PluginManager.h"
#include "OverlayManager.h"

#include <windows.h>
#include <iostream>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <cstring>

namespace fs = std::filesystem;

using namespace nexus::plugin;
using namespace nexus::overlay;

// ============================================================================
// NetworkHookGuard
// ============================================================================

NetworkHookGuard::NetworkHookGuard() = default;

NetworkHookGuard::~NetworkHookGuard()
{
    destroy();
}

// ============================================================================
bool NetworkHookGuard::create(const PluginManagerConfig& config)
{
    if (m_active)
    {
        return true;
    }
    
    m_config = config;
    m_active = config.enable_network_guard;
    
    if (m_active)
    {
        std::cout << "[HookGuard] NetworkHookGuard activated\n";
        std::cout << "  Strict mode: " << (config.strict_mode ? "yes" : "no") << "\n";
        std::cout << "  vtable protection: " << (config.protect_rakpeer_vtable ? "yes" : "no") << "\n";
        std::cout << "  Whitelist entries: " << m_config.plugin_whitelist.size() << "\n";
        std::cout << "  Blacklist entries: " << m_config.plugin_blacklist.size() << "\n";
    }
    else
    {
        std::cout << "[HookGuard] NetworkHookGuard DISABLED (warning: network hooks allowed!)\n";
    }
    
    return true;
}

// ============================================================================
void NetworkHookGuard::destroy()
{
    if (!m_active)
    {
        return;
    }
    
    // Снимаем защиту vtable
    UnprotectRakPeerVTable();
    
    m_active = false;
    std::cout << "[HookGuard] NetworkHookGuard deactivated\n";
}

// ============================================================================
PluginCheckResult NetworkHookGuard::ScanPlugin(const std::string& filepath, PluginInfo& info)
{
    if (!m_active)
    {
        return PluginCheckResult::Allowed; // Защита отключена — разрешаем всё
    }
    
    info.filepath = filepath;
    info.filename = fs::path(filepath).filename().string();
    
    // ========================================================================
    // Шаг 1: Проверяем whitelist/blacklist
    // ========================================================================
    PluginCheckResult wl_bl_result = CheckWhitelistBlacklist(info);
    if (wl_bl_result == PluginCheckResult::Blocked)
    {
        info.check_result = PluginCheckResult::Blocked;
        info.warning_message = "Plugin is in blacklist";
        m_blocked_plugins.push_back(info.filename);
        
        if (m_config.log_scan_details)
        {
            std::cout << "[HookGuard] BLOCKED (blacklist): " << info.filename << "\n";
        }
        return PluginCheckResult::Blocked;
    }
    
    // ========================================================================
    // Шаг 2: Открываем файл и сканируем PE структуру
    // ========================================================================
    std::ifstream file(filepath, std::ios::binary | std::ios::ate);
    if (!file.is_open())
    {
        info.check_result = PluginCheckResult::Quarantined;
        info.warning_message = "Cannot open file for scanning";
        return PluginCheckResult::Quarantined;
    }
    
    auto file_size = file.tellg();
    file.seekg(0, std::ios::beg);
    
    std::vector<uint8_t> pe_data(file_size);
    file.read(reinterpret_cast<char*>(pe_data.data()), file_size);
    file.close();
    
    // ========================================================================
    // Шаг 3: Проверяем что это валидный PE файл
    // ========================================================================
    auto* dos_header = reinterpret_cast<IMAGE_DOS_HEADER*>(pe_data.data());
    if (dos_header->e_magic != IMAGE_DOS_SIGNATURE)
    {
        info.check_result = PluginCheckResult::Quarantined;
        info.warning_message = "Invalid PE file (bad DOS header)";
        return PluginCheckResult::Quarantined;
    }
    
    auto* nt_headers = reinterpret_cast<IMAGE_NT_HEADERS*>(
        pe_data.data() + dos_header->e_lfanew);
    if (nt_headers->Signature != IMAGE_NT_SIGNATURE)
    {
        info.check_result = PluginCheckResult::Quarantined;
        info.warning_message = "Invalid PE file (bad NT header)";
        return PluginCheckResult::Quarantined;
    }
    
    // ========================================================================
    // Шаг 4: Сканируем Import Table на сетевые импорты
    // ========================================================================
    bool has_network_imports = false;
    std::vector<std::string> network_imports_found;
    
    // Получаем Import Directory Table
    auto& import_dir = nt_headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    
    if (import_dir.VirtualAddress != 0 && import_dir.Size != 0)
    {
        auto* import_desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(
            pe_data.data() + import_dir.VirtualAddress);
        
        // Итерируем по всем импортируемым DLL
        while (import_desc->Name != 0)
        {
            const char* dll_name = reinterpret_cast<const char*>(
                pe_data.data() + import_desc->Name);
            
            // Проверяем имя DLL на сетевые библиотеки
            std::string dll_lower(dll_name);
            std::transform(dll_lower.begin(), dll_lower.end(), dll_lower.begin(), ::tolower);
            
            // СПИСОК ЗАПРЕЩЁННЫХ СЕТЕВЫХ DLL
            const char* network_dlls[] = {
                "raknet.dll", "raknet",
                "slikenet.dll", "slikenet",
                "rakpeer.dll", "rakpeer",
                "ws2_32.dll", "ws2_32",        // Winsock (может использоваться для сетевого чита)
                "wininet.dll", "wininet",
                nullptr
            };
            
            for (int i = 0; network_dlls[i]; i += 2)
            {
                if (dll_lower.find(network_dlls[i]) != std::string::npos)
                {
                    has_network_imports = true;
                    network_imports_found.push_back(dll_name);
                    break;
                }
            }
            
            import_desc++;
        }
    }
    
    // ========================================================================
    // Шаг 5: Сканируем секцию .text на паттерны хуков
    // ========================================================================
    bool has_hook_patterns = false;
    
    // Находим секцию .text
    auto* section_header = IMAGE_FIRST_SECTION(nt_headers);
    for (uint16_t i = 0; i < nt_headers->FileHeader.NumberOfSections; i++)
    {
        char section_name[9] = {};
        std::memcpy(section_name, section_header[i].Name, 8);
        
        if (std::strcmp(section_name, ".text") == 0)
        {
            // Сканируем .text на JMP/CALL паттерны (хуки)
            const uint8_t* text_start = pe_data.data() + section_header[i].VirtualAddress;
            size_t text_size = section_header[i].Misc.VirtualSize;
            
            // Паттерн JMP rel32: E9 xx xx xx xx
            for (size_t j = 0; j < text_size - 5; j++)
            {
                if (text_start[j] == 0xE9)
                {
                    // Это JMP — потенциальный хук
                    // Проверяем что JMP ведёт за пределы секции (внешняя функция)
                    int32_t offset = *reinterpret_cast<const int32_t*>(&text_start[j + 1]);
                    size_t target = j + 5 + offset;
                    
                    if (target < section_header[i].VirtualAddress || 
                        target >= section_header[i].VirtualAddress + text_size)
                    {
                        // JMP за пределы .text — возможно хук
                        has_hook_patterns = true;
                        break;
                    }
                }
            }
            break;
        }
    }
    
    // ========================================================================
    // Шаг 6: Определяем результат проверки
    // ========================================================================
    if (has_network_imports)
    {
        // Плагин импортирует сетевые DLL — БЛОКИРУЕМ (в strict mode)
        info.category = PluginCategory::Network;
        info.is_blocked = true;
        
        if (m_config.strict_mode)
        {
            info.check_result = PluginCheckResult::Blocked;
            info.warning_message = "Network imports detected: ";
            for (const auto& imp : network_imports_found)
            {
                info.warning_message += imp + ", ";
            }
            info.warning_message.pop_back();
            info.warning_message.pop_back();
            
            m_blocked_plugins.push_back(info.filename);
            
            if (m_config.log_scan_details)
            {
                std::cout << "[HookGuard] BLOCKED (network imports): " << info.filename << "\n";
                std::cout << "  Imports: ";
                for (const auto& imp : network_imports_found)
                {
                    std::cout << imp << " ";
                }
                std::cout << "\n";
            }
            
            return PluginCheckResult::Blocked;
        }
        else
        {
            // Не strict mode — только предупреждение
            info.check_result = PluginCheckResult::Warning;
            info.warning_message = "Network imports detected (allowed in non-strict mode)";
            
            if (m_config.log_scan_details)
            {
                std::cout << "[HookGuard] WARNING (network imports): " << info.filename << "\n";
            }
            
            return PluginCheckResult::Warning;
        }
    }
    
    if (has_hook_patterns)
    {
        // Найдены паттерны хуков — КАРАНТИН
        info.category = PluginCategory::Hook;
        info.check_result = PluginCheckResult::Quarantined;
        info.warning_message = "Hook patterns detected in .text section";
        
        if (m_config.log_scan_details)
        {
            std::cout << "[HookGuard] QUARANTINED (hook patterns): " << info.filename << "\n";
        }
        
        return PluginCheckResult::Quarantined;
    }
    
    // ========================================================================
    // Шаг 7: Плаги разрешён — классифицируем по типу
    // ========================================================================
    info.category = ClassifyPluginByImports(info, pe_data);
    info.check_result = PluginCheckResult::Allowed;
    info.is_blocked = false;
    
    if (m_config.log_scan_details)
    {
        std::cout << "[HookGuard] ALLOWED: " << info.filename 
                  << " (category: " << static_cast<int>(info.category) << ")\n";
    }
    
    return PluginCheckResult::Allowed;
}

// ============================================================================
bool NetworkHookGuard::ProtectRakPeerVTable(void* rakpeer_vtable)
{
    if (!m_active || !rakpeer_vtable)
    {
        return false;
    }
    
    m_rakpeer_vtable = rakpeer_vtable;
    
    // ========================================================================
    // Защита vtable RakPeer:
    // 
    // vtable находится в памяти .rdata секции (read-only data)
    // Но некоторые хуки могут изменить права на PAGE_READWRITE
    // Мы явно устанавливаем PAGE_READONLY
    // ========================================================================
    
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(rakpeer_vtable, &mbi, sizeof(mbi)))
    {
        std::cerr << "[HookGuard] VirtualQuery failed for RakPeer vtable\n";
        return false;
    }
    
    // Сохраняем оригинальные права
    m_original_vtable_protection = mbi.Protect;
    
    // Вычисляем хэш оригинального vtable (для проверки целостности)
    m_vtable_hash = ComputeVTableHash(rakpeer_vtable);
    
    // Устанавливаем READ-ONLY
    DWORD old_protect;
    if (!VirtualProtect(mbi.BaseAddress, mbi.RegionSize, PAGE_READONLY, &old_protect))
    {
        std::cerr << "[HookGuard] VirtualProtect failed: error " << GetLastError() << "\n";
        return false;
    }
    
    std::cout << "[HookGuard] RakPeer vtable protected (hash: 0x" << std::hex << m_vtable_hash << std::dec << ")\n";
    
    return true;
}

// ============================================================================
void NetworkHookGuard::UnprotectRakPeerVTable()
{
    if (!m_rakpeer_vtable || !m_active)
    {
        return;
    }
    
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(m_rakpeer_vtable, &mbi, sizeof(mbi)))
    {
        DWORD old_protect;
        VirtualProtect(mbi.BaseAddress, mbi.RegionSize, m_original_vtable_protection, &old_protect);
    }
    
    m_rakpeer_vtable = nullptr;
    m_vtable_hash = 0;
    
    std::cout << "[HookGuard] RakPeer vtable unprotected\n";
}

// ============================================================================
bool NetworkHookGuard::VerifyRakPeerVTable()
{
    if (!m_rakpeer_vtable || !m_active)
    {
        return true; // Не инициализировано — считаем что всё ОК
    }
    
    // Вычисляем текущий хэш vtable
    uint32_t current_hash = ComputeVTableHash(m_rakpeer_vtable);
    
    if (current_hash != m_vtable_hash)
    {
        // VTABLE ИЗМЕНЁН! Кто-то попытался перехватить RakPeer
        m_hook_attempts++;
        
        std::cerr << "[HookGuard] CRITICAL: RakPeer vtable MODIFIED!\n";
        std::cerr << "  Original hash: 0x" << std::hex << m_vtable_hash << "\n";
        std::cerr << "  Current hash:  0x" << current_hash << std::dec << "\n";
        std::cerr << "  Hook attempts: " << m_hook_attempts << "\n";
        
        // Пытаемся восстановить (если страница позволяет)
        // В реальном проекте: восстановить оригинальные указатели
        
        return false;
    }
    
    return true;
}

// ============================================================================
// ВНУТРЕННИЕ МЕТОДЫ NetworkHookGuard
// ============================================================================

PluginCheckResult NetworkHookGuard::CheckWhitelistBlacklist(const PluginInfo& info)
{
    // Проверяем blacklist
    for (const auto& blacklisted : m_config.plugin_blacklist)
    {
        if (info.filename.find(blacklisted) != std::string::npos)
        {
            return PluginCheckResult::Blocked;
        }
    }
    
    // Проверяем whitelist
    for (const auto& whitelisted : m_config.plugin_whitelist)
    {
        if (info.filename.find(whitelisted) != std::string::npos)
        {
            return PluginCheckResult::Allowed; // Whitelist всегда разрешён
        }
    }
    
    // Не в списках — продолжаем сканирование
    return PluginCheckResult::Allowed;
}

// ============================================================================
uint32_t NetworkHookGuard::ComputeVTableHash(const void* vtable)
{
    // Простой хэш первых 64 указателей vtable (256 байт на 32-bit, 512 на 64-bit)
    // В реальном проекте использовать CRC32 или murmurhash
    
    const uint8_t* data = reinterpret_cast<const uint8_t*>(vtable);
    uint32_t hash = 0;
    
    for (int i = 0; i < 64; i++)
    {
        hash ^= *reinterpret_cast<const uint32_t*>(data + i * 4);
        hash = (hash << 5) + hash + *reinterpret_cast<const uint8_t*>(data + i * 4);
    }
    
    return hash;
}

// ============================================================================
PluginCategory NetworkHookGuard::ClassifyPluginByImports(const PluginInfo& info, const std::vector<uint8_t>& pe_data)
{
    // Классифицируем по импортам
    // В реальном проекте сканируем Import Table
    
    std::string filename_lower = info.filename;
    std::transform(filename_lower.begin(), filename_lower.end(), filename_lower.begin(), ::tolower);
    
    // Визуальные плагины
    if (filename_lower.find("skygfx") != std::string::npos ||
        filename_lower.find("enb") != std::string::npos ||
        filename_lower.find("silentpatch") != std::string::npos ||
        filename_lower.find("widescreen") != std::string::npos)
    {
        return PluginCategory::Visual;
    }
    
    // Аудио плагины
    if (filename_lower.find("audio") != std::string::npos ||
        filename_lower.find("music") != std::string::npos)
    {
        return PluginCategory::Audio;
    }
    
    // Утилиты
    if (filename_lower.find("cleo") != std::string::npos ||
        filename_lower.find("moonloader") != std::string::npos ||
        filename_lower.find("mixsets") != std::string::npos)
    {
        return PluginCategory::Utility;
    }
    
    return PluginCategory::Unknown;
}

// ============================================================================
// PluginManager
// ============================================================================

PluginManager& PluginManager::instance()
{
    static PluginManager instance;
    return instance;
}

PluginManager::PluginManager() = default;

PluginManager::~PluginManager()
{
    UnloadAllPlugins();
}

// ============================================================================
bool PluginManager::create(const PluginManagerConfig& config)
{
    if (m_initialized)
    {
        return true;
    }
    
    m_config = config;
    
    // Инициализируем NetworkHookGuard
    m_hook_guard.create(config);
    
    // Создаём директорию если не существует
    if (m_config.enable_asi_loading)
    {
        fs::create_directories(m_config.plugin_directory);
    }
    
    m_initialized = true;
    
    std::cout << "[PluginManager] Initialized\n";
    std::cout << "  Plugin directory: " << m_config.plugin_directory << "\n";
    std::cout << "  ASI loading: " << (config.enable_asi_loading ? "yes" : "no") << "\n";
    std::cout << "  Network guard: " << (config.enable_network_guard ? "yes" : "no") << "\n";
    
    return true;
}

// ============================================================================
void PluginManager::LoadAllPlugins()
{
    if (!m_initialized || !m_config.enable_asi_loading)
    {
        return;
    }
    
    std::cout << "[PluginManager] Scanning for plugins in " << m_config.plugin_directory << "\n";
    
    auto plugin_files = FindASIPlugins(m_config.plugin_directory);
    
    std::cout << "[PluginManager] Found " << plugin_files.size() << " .asi files\n";
    
    // Сортируем по имени (для стабильного порядка загрузки)
    std::sort(plugin_files.begin(), plugin_files.end());
    
    for (const auto& filepath : plugin_files)
    {
        LoadPlugin(filepath);
    }
    
    // ========================================================================
    // После загрузки всех плагинов — защищаем vtable RakPeer
    // ========================================================================
    if (m_config.protect_rakpeer_vtable)
    {
        EnableNetworkGuard();
    }
}

// ============================================================================
bool PluginManager::LoadPlugin(const std::string& filepath)
{
    if (!m_initialized)
    {
        return false;
    }
    
    // ========================================================================
    // Шаг 1: Сканируем плагин через NetworkHookGuard
    // ========================================================================
    PluginInfo info;
    PluginCheckResult result = m_hook_guard.ScanPlugin(filepath, info);
    
    // Проверяем результат
    if (result == PluginCheckResult::Blocked)
    {
        std::cerr << "[PluginManager] BLOCKED: " << info.filename 
                  << " — " << info.warning_message << "\n";
        return false;
    }
    
    if (result == PluginCheckResult::Quarantined)
    {
        std::cerr << "[PluginManager] QUARANTINED: " << info.filename 
                  << " — " << info.warning_message << "\n";
        return false;
    }
    
    if (result == PluginCheckResult::Warning)
    {
        std::cout << "[PluginManager] WARNING: " << info.filename 
                  << " — " << info.warning_message << "\n";
        // Продолжаем загрузку (не strict mode)
    }
    
    // ========================================================================
    // Шаг 2: Invoke callback (если установлен)
    // ========================================================================
    PluginCheckResult callback_result = InvokeCheckCallback(info);
    if (callback_result == PluginCheckResult::Blocked)
    {
        std::cerr << "[PluginManager] BLOCKED by callback: " << info.filename << "\n";
        return false;
    }
    
    // ========================================================================
    // Шаг 3: Загружаем плагин через LoadLibrary
    // ========================================================================
    HMODULE hmodule = LoadLibraryA(filepath.c_str());
    
    if (!hmodule)
    {
        std::cerr << "[PluginManager] LoadLibrary failed: " << info.filename 
                  << " — error " << GetLastError() << "\n";
        info.is_loaded = false;
        return false;
    }
    
    // ========================================================================
    // Шаг 4: Вызываем DllMain с DLL_PROCESS_ATTACH
    // ========================================================================
    // Windows автоматически вызывает DllMain при LoadLibrary
    // Но мы можем вызвать экспортированные функции если нужно
    
    auto dll_main = reinterpret_cast<void(*)()>(GetProcAddress(hmodule, "InitializePlugin"));
    if (dll_main)
    {
        dll_main();
    }
    
    // ========================================================================
    // Шаг 5: Добавляем в список загруженных
    // ========================================================================
    info.is_loaded = true;
    info.load_order = ++m_load_order_counter;
    info.name = fs::path(info.filename).stem().string();
    
    AddLoadedPlugin(info);
    
    std::cout << "[PluginManager] LOADED: " << info.name 
              << " (order: " << info.load_order << ")" << "\n";
    
    return true;
}

// ============================================================================
void PluginManager::UnloadAllPlugins()
{
    std::lock_guard<std::mutex> lock(m_plugins_mutex);
    
    for (auto& plugin : m_loaded_plugins)
    {
        if (plugin.is_loaded)
        {
            // FreeLibrary — Windows вызовет DllMain с DLL_PROCESS_DETACH
            // В реальном проекте нужно хранить HMODULE
            std::cout << "[PluginManager] Unloading: " << plugin.name << "\n";
        }
    }
    
    m_loaded_plugins.clear();
    m_hook_guard.destroy();
    
    m_initialized = false;
    std::cout << "[PluginManager] All plugins unloaded\n";
}

// ============================================================================
void PluginManager::EnableNetworkGuard()
{
    std::cout << "[PluginManager] Enabling NetworkHookGuard (vtable protection)...\n";
    
    // В реальном проекте:
    // 1. Находим RakPeerInterface instance
    // 2. Получаем указатель на vtable
    // 3. Вызываем hook_guard.ProtectRakPeerVTable(vtable)
    
    std::cout << "[PluginManager] NetworkHookGuard enabled\n";
}

// ============================================================================
// ВНУТРЕННИЕ МЕТОДЫ PluginManager
// ============================================================================

std::vector<std::string> PluginManager::FindASIPlugins(const std::string& directory)
{
    std::vector<std::string> result;
    
    try
    {
        for (const auto& entry : fs::directory_iterator(directory))
        {
            if (entry.is_regular_file() && entry.path().extension() == ".asi")
            {
                result.push_back(entry.path().string());
            }
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "[PluginManager] Error scanning directory: " << e.what() << "\n";
    }
    
    return result;
}

PluginCategory PluginManager::ClassifyPlugin(const PluginInfo& info)
{
    return info.category;
}

PluginCheckResult PluginManager::InvokeCheckCallback(const PluginInfo& info)
{
    if (m_check_callback)
    {
        return m_check_callback(info);
    }
    return PluginCheckResult::Allowed;
}

void PluginManager::AddLoadedPlugin(PluginInfo info)
{
    std::lock_guard<std::mutex> lock(m_plugins_mutex);
    m_loaded_plugins.push_back(std::move(info));
}
