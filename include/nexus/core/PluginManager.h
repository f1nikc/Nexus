#pragma once
/**
 * @file PluginManager.h
 * @brief Менеджер ASI плагинов + NetworkHookGuard (Stage 3)
 * 
 * ЭТОТ МОДУЛЬ РЕШАЕТ ДВЕ КРИТИЧЕСКИЕ ЗАДАЧИ:
 * 
 * 1. ASI LOADER:
 *    Загружает .asi плагины из директории GTA:SA\scripts\
 *    Сортирует по приоритету, проверяет совместимость
 * 
 * 2. NETWORK HOOK GUARD:
 *    ПРЕДОТВРАЩАЕТ конфликт сторонних плагинов с NexusNet!
 *    
 *    ПРОБЛЕМА:
 *    Сторонние .asi плагины (например, сетевые читы, мультичиты)
 *    могут перехватывать те же функции RakNet/SLikeNet что и NexusNet.
 *    Это приводит к:
 *    - Потере пакетов
 *    - Крашам при вызовах RakPeer
 *    - Конфликтам хуков (double-hook)
 *    - "Невидимым диалогам" (если плагин перехватывает Dialog RPC)
 *    
 *    РЕШЕНИЕ:
 *    NetworkHookGuard:
 *    a) Сканирует .asi файлы ПЕРЕД загрузкой
 *    b) Проверяет импорты на наличие RakNet/RakNetNetwork functions
 *    c) Блокирует загрузку плагинов с сетевыми хуками
 *    d) Защищает vtable RakPeer от модификации после загрузки
 * 
 * АРХИТЕКТУРА NetworkHookGuard:
 * 
 *   ┌─────────────────────────────────────────────────────────────┐
 *   │                    PluginManager                             │
 *   │                                                               │
 *   │  ┌───────────────────────────────────────────────────────┐  │
 *   │  │              NetworkHookGuard                          │  │
 *   │  │                                                         │  │
 *   │  │  [PE Scanner] → [Import Check] → [Allow/Block]       │  │
 *   │  │       ↓                ↓                  ↓             │  │
 *   │  │  Ищем: RakNet       Сравниваем      Разрешаем или      │  │
 *   │  │         SLikeNet    с whitelist     блокируем          │  │
 *   │  │         RakPeer     функциями       загрузку           │  │
 *   │  │                                                         │  │
 *   │  │  [vtable Protection] — после загрузки всех плагинов   │  │
 *   │  │     защем vtable RakPeer от изменений                 │  │
 *   │  └───────────────────────────────────────────────────────┘  │
 *   └─────────────────────────────────────────────────────────────┘
 * 
 * ВАЖНО: Визуальные плагины (SkyGfx, ENB, SilentPatch) РАЗРЕШЕНЫ!
 * Они не трогают сеть и работают нормально.
 * 
 * @author SAMP-NEXUS Team
 * @date 2025
 */

#include "nexus/core/OverlayTypes.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <functional>
#include <memory>
#include <mutex>

namespace nexus::plugin
{
    // ============================================================================
    /// <summary>
    /// Конфигурация PluginManager
    /// </summary>
    struct PluginManagerConfig
    {
        /// Путь к директории с .asi плагинами
        std::string plugin_directory = "scripts\\";
        
        /// Включить загрузку .asi плагинов
        bool enable_asi_loading = true;
        
        /// Включить NetworkHookGuard
        bool enable_network_guard = true;
        
        /// Строго блокировать все плагины с импортами RakNet
        /// Если false — только предупреждать (режим разработки)
        bool strict_mode = true;
        
        /// Whitelist разрешённых плагинов (даже если имеют сетевые импорты)
        std::vector<std::string> plugin_whitelist;
        
        /// Blacklist заблокированных плагинов (даже если не сетевые)
        std::vector<std::string> plugin_blacklist;
        
        /// Логировать детали проверки плагинов
        bool log_scan_details = true;
        
        /// Защитить vtable RakPeer после загрузки плагинов
        bool protect_rakpeer_vtable = true;
    };
    
    // ============================================================================
    /// <summary>
    /// NetworkHookGuard — защита сетевых функций от сторонних хуков
    /// 
    /// МЕХАНИЗМ ЗАЩИТЫ:
    /// 
    /// 1. ПРЕ-СКАНИРОВАНИЕ (до загрузки плагина):
    ///    - Открываем .asi как PE файл
    ///    - Сканируем Import Table (IAT)
    ///    - Ищем импорты из raknet.dll, SLikeNet.dll
    ///    - Ищем паттерны хуков (MinHook, Detours, vtable patch)
    /// 
    /// 2. ПОСТ-ЗАЩИТА (после загрузки всех плагинов):
    ///    - Находим vtable RakPeerInterface
    ///    - Делаем страницу памяти READ-ONLY (VirtualProtect)
    ///    - Устанавливаем callback на попытку изменения
    ///    - Если плагин пытается перехватить RakNet — блокируем
    /// 
    /// 3. RUNTIME-МОНИТОРИНГ:
    ///    - Периодически проверяем что vtable не изменён
    ///    - Если обнаружена модификация — логируем и восстанавливаем
    /// </summary>
    class NetworkHookGuard
    {
    public:
        /// Конструктор
        NetworkHookGuard();
        ~NetworkHookGuard();
        
        // ========================================================================
        /// <summary>
        /// Инициализировать NetworkHookGuard
        /// Вызывается ПЕРЕД загрузкой плагинов
        /// </summary>
        bool create(const PluginManagerConfig& config);
        
        /// <summary>
        /// Освободить ресурсы
        /// </summary>
        void destroy();
        
        // ========================================================================
        /// <summary>
        /// Проверить .asi файл перед загрузкой
        /// 
        /// ЭТО КРИТИЧЕСКИЙ МЕТОД!
        /// Он сканирует PE файл и определяет можно ли загружать плагин.
        /// 
        /// @param filepath Полный путь к .asi файлу
        /// @param[out] info Информация о плагине (заполняется при проверке)
        /// @return PluginCheckResult — Allowed, Blocked, Quarantined, Warning
        /// </summary>
        PluginCheckResult ScanPlugin(const std::string& filepath, PluginInfo& info);
        
        // ========================================================================
        /// <summary>
        /// Защитить vtable RakPeer после загрузки всех плагинов
        /// 
        /// Делает страницу памяти с vtable READ-ONLY.
        /// Любой попытке перехвата (MinHook, Detours) будет заблокирован.
        /// 
        /// @param rakpeer_vtable Указатель на vtable RakPeerInterface
        /// @return true если защита установлена
        /// </summary>
        bool ProtectRakPeerVTable(void* rakpeer_vtable);
        
        /// <summary>
        /// Снять защиту vtable (для отладки)
        /// </summary>
        void UnprotectRakPeerVTable();
        
        // ========================================================================
        /// <summary>
        /// Проверить что vtable не был изменён
        /// Вызывается периодически из игрового цикла
        /// 
        /// @return true если vtable в порядке
        /// </summary>
        bool VerifyRakPeerVTable();
        
        // ========================================================================
        /// <summary>
        /// Получить список заблокированных плагинов
        /// </summary>
        [[nodiscard]] const std::vector<std::string>& blocked_plugins() const noexcept 
        { return m_blocked_plugins; }
        
        /// <summary>
        /// Получить количество попыток перехвата RakNet
        /// </summary>
        [[nodiscard]] uint32_t hook_attempts() const noexcept 
        { return m_hook_attempts; }
        
        /// Включена ли защита
        [[nodiscard]] bool is_active() const noexcept { return m_active; }
        
    private:
        /// ========================================================================
        /// Внутренние методы сканирования PE
        /// ========================================================================
        
        /// Сканировать Import Table PE файла
        bool ScanImportTable(const void* pe_data, size_t pe_size, PluginInfo& info);
        
        /// Проверить импорты на наличие сетевых функций
        bool CheckNetworkImports(const std::vector<std::string>& imports, PluginInfo& info);
        
        /// Ищем паттерны хуков в секции .text
        bool ScanForHookPatterns(const void* pe_data, size_t pe_size, PluginInfo& info);
        
        /// Проверить плагин по whitelist/blacklist
        PluginCheckResult CheckWhitelistBlacklist(const PluginInfo& info);
        
        // ========================================================================
        // Поля
        // ========================================================================
        
        /// Конфигурация
        PluginManagerConfig m_config;
        
        /// Активна ли защита
        bool m_active = false;
        
        /// Оригинальные права доступа к странице vtable (для восстановления)
        DWORD m_original_vtable_protection = 0;
        
        /// Указатель на vtable RakPeer (для проверки)
        void* m_rakpeer_vtable = nullptr;
        
        /// Хэш оригинального vtable (для VerifyRakPeerVTable)
        uint32_t m_vtable_hash = 0;
        
        /// Список заблокированных плагинов
        std::vector<std::string> m_blocked_plugins;
        
        /// Счётчик попыток перехвата
        uint32_t m_hook_attempts = 0;
    };
    
    // ============================================================================
    /// <summary>
    /// PluginManager — Singleton
    /// Загружает .asi плагины и управляет NetworkHookGuard
    /// </summary>
    class PluginManager
    {
    public:
        // ========================================================================
        // Singleton
        // ========================================================================
        
        /// Получить единственный экземпляр
        static PluginManager& instance();
        
        /// Конструктор / Деструктор
        PluginManager();
        ~PluginManager();
        
        // Запрещаем копирование/перемещение
        PluginManager(const PluginManager&) = delete;
        PluginManager& operator=(const PluginManager&) = delete;
        PluginManager(PluginManager&&) = delete;
        PluginManager& operator=(PluginManager&&) = delete;
        
        // ========================================================================
        // Lifecycle
        // ========================================================================
        
        /// <summary>
        /// Инициализировать PluginManager
        /// Вызывается при старте клиента
        /// </summary>
        bool create(const PluginManagerConfig& config = PluginManagerConfig{});
        
        /// <summary>
        /// Загрузить все .asi плагины из директории
        /// Вызывается ПОСЛЕ инициализации NexusNet
        /// </summary>
        void LoadAllPlugins();
        
        /// <summary>
        /// Загрузить один .asi плагин
        /// 
        /// @param filepath Полный путь к .asi файлу
        /// @return true если плагин загружен
        /// </summary>
        bool LoadPlugin(const std::string& filepath);
        
        /// <summary>
        /// Выгрузить все плагины
        /// Вызывается при выходе из игры
        /// </summary>
        void UnloadAllPlugins();
        
        /// <summary>
        /// Защитить сетевые функции (вызывается после загрузки плагинов)
        /// </summary>
        void EnableNetworkGuard();
        
        // ========================================================================
        // Queries
        // ========================================================================
        
        /// Получить список загруженных плагинов
        [[nodiscard]] const std::vector<PluginInfo>& loaded_plugins() const noexcept 
        { return m_loaded_plugins; }
        
        /// Получить NetworkHookGuard
        [[nodiscard]] NetworkHookGuard& hook_guard() noexcept { return m_hook_guard; }
        [[nodiscard]] const NetworkHookGuard& hook_guard() const noexcept { return m_hook_guard; }
        
        /// Количество загруженных плагинов
        [[nodiscard]] size_t plugin_count() const noexcept { return m_loaded_plugins.size(); }
        
        /// Количество заблокированных плагинов
        [[nodiscard]] size_t blocked_count() const noexcept 
        { return m_hook_guard.blocked_plugins().size(); }
        
        // ========================================================================
        // Callbacks
        // ========================================================================
        
        /// Установить callback проверки плагина
        void set_check_callback(PluginCheckCallback cb) { m_check_callback = std::move(cb); }
        
    private:
        /// ========================================================================
        /// Внутренние методы
        /// ========================================================================
        
        /// Найти все .asi файлы в директории
        std::vector<std::string> FindASIPlugins(const std::string& directory);
        
        /// Классифицировать плагин по импортам
        PluginCategory ClassifyPlugin(const PluginInfo& info);
        
        /// Вызвать callback проверки (если установлен)
        PluginCheckResult InvokeCheckCallback(const PluginInfo& info);
        
        /// Добавить плагин в список загруженных
        void AddLoadedPlugin(PluginInfo info);
        
        // ========================================================================
        // Поля
        // ========================================================================
        
        /// Конфигурация
        PluginManagerConfig m_config;
        
        /// NetworkHookGuard — защита сети
        NetworkHookGuard m_hook_guard;
        
        /// Список загруженных плагинов
        std::vector<PluginInfo> m_loaded_plugins;
        
        /// Флаг инициализации
        bool m_initialized = false;
        
        /// Порядок загрузки (для load_order)
        uint32_t m_load_order_counter = 0;
        
        /// Callback
        PluginCheckCallback m_check_callback;
        
        /// Мьютекс для защиты списка плагинов
        std::mutex m_plugins_mutex;
    };
    
} // namespace nexus::plugin
