#pragma once
/**
 * @file OverlayTypes.h
 * @brief Типы данных для ImGui Overlay и DirectX 9 (Stage 3)
 * 
 * Этот файл определяет:
 * 1. Конфигурацию ImGui overlay (шрифты, цвета, стили)
 * 2. Типы окон отладки (статистика сети, диалоги, плагины)
 * 3. Состояние overlay (видимость, фокус, блокировка ввода)
 * 4. Типы для PluginManager (ASI plugin классификация)
 * 
 * GTA:SA использует DirectX 9.0c для рендеринга.
 * Мы перехватываем IDirect3DDevice9::Present() для отрисовки ImGui поверх игры.
 * 
 * @author SAMP-NEXUS Team
 * @date 2025
 */

#include <cstdint>
#include <string>
#include <vector>
#include <functional>

namespace nexus::overlay
{
    // ============================================================================
    /// <summary>
    /// Состояние ImGui overlay
    /// Определяет видимость, фокус и поведение ввода
    /// </summary>
    enum class OverlayState : uint8_t
    {
        Hidden,                 ///< Скрыт (не рендерится, не обрабатывает ввод)
        Visible,                ///< Видим (рендерится, обрабатывает ввод)
        VisibleNoInput          ///< Видим но НЕ обрабатывает ввод (прозрачный для кликов)
    };
    
    // ============================================================================
    /// <summary>
    /// Тип окна отладки ImGui
    /// Каждое окно показывает определённую статистику
    /// </summary>
    enum class DebugWindowType : uint8_t
    {
        NetworkStats,           ///< Статистика сети (NexusNet)
        DialogStats,            ///< Статистика диалогов (DialogManager)
        PluginStatus,           ///< Статус загруженных ASI плагинов
        PacketInspector,        ///< Инспектор пакетов (raw данные)
        PerformanceGraph,       ///< График производительности (FPS, ping)
        Console                 ///< Консоль отладки (логи)
    };
    
    // ============================================================================
    /// <summary>
    /// Конфигурация шрифта ImGui
    /// </summary>
    struct FontConfig
    {
        /// Путь к файлу шрифта (пустой = использовать встроенный)
        std::string font_path;
        
        /// Размер шрифта в пикселях
        float font_size = 16.0f;
        
        /// Поддержка кириллицы (для русских серверов)
        bool enable_cyrillic = true;
        
        /// Диапазон символов (по умолчанию: ASCII + Cyrillic)
        const uint16_t* glyph_ranges = nullptr;
    };
    
    // ============================================================================
    /// <summary>
    /// Конфигурация ImGui overlay
    /// </summary>
    struct OverlayConfig
    {
        /// Клавиша переключения overlay (по умолчанию: F4)
        int toggle_key = 0x73; // VK_F4
        
        /// Начальное состояние overlay
        OverlayState initial_state = OverlayState::Hidden;
        
        /// Конфигурация шрифта
        FontConfig font;
        
        /// Включить окно статистики сети
        bool show_network_stats = true;
        
        /// Включить окно статистики диалогов
        bool show_dialog_stats = true;
        
        /// Включить окно статуса плагинов
        bool show_plugin_status = true;
        
        /// Включить инспектор пакетов
        bool show_packet_inspector = false;
        
        /// Включить график производительности
        bool show_performance_graph = true;
        
        /// Включить консоль отладки
        bool show_console = true;
        
        /// Позиция окна статистики сети (x, y)
        float network_stats_pos[2] = { 10.0f, 10.0f };
        
        /// Размер окна статистики сети (width, height)
        float network_stats_size[2] = { 350.0f, 280.0f };
        
        /// Прозрачность фона overlay (0.0 = полностью прозрачный)
        float background_alpha = 0.85f;
    };
    
    // ============================================================================
    /// <summary>
    /// Классификация ASI плагина
    /// Определяет какие права имеет плагин
    /// </summary>
    enum class PluginCategory : uint8_t
    {
        Visual,                 ///< Визуальный плагин (SkyGfx, ENB) — разрешено
        Audio,                  ///< Аудио плагин — разрешено
        Utility,                ///< Утилиты (cleo, moonloader) — разрешено с ограничениями
        Network,                ///< Сетевой плагин — ЗАПРЕЩЁН (конфликт с NexusNet)
        Hook,                   ///< Плагин с хуками — ПРОВЕРЯТЬ
        Unknown                 ///< Неизвестный — КАРАНТИН
    };
    
    // ============================================================================
    /// <summary>
    /// Результат проверки безопасности плагина
    /// </summary>
    enum class PluginCheckResult : uint8_t
    {
        Allowed,                ///< Плагин разрешён к загрузке
        Blocked,                ///< Плагин заблокирован (сетевой конфликт)
        Quarantined,            ///< Плагин в карантине (требует проверки)
        Warning                 ///< Плагин разрешён но с предупреждением
    };
    
    // ============================================================================
    /// <summary>
    /// Информация о загруженном ASI плагине
    /// </summary>
    struct PluginInfo
    {
        std::string     filename;           ///< Имя файла (.asi)
        std::string     filepath;           ///< Полный путь
        std::string     name;               ///< Отображаемое имя
        std::string     version;            ///< Версия (если определена)
        std::string     author;             ///< Автор (если определена)
        PluginCategory  category;           ///< Категория
        PluginCheckResult check_result;     ///< Результат проверки
        bool            is_loaded;          ///< Загружен ли в память
        bool            is_blocked;         ///< Заблокирован ли NetworkHookGuard
        uint32_t        load_order;         ///< Порядок загрузки
        std::string     warning_message;    ///< Сообщение предупреждения
        
        /// Проверить что плагин разрешён
        [[nodiscard]] bool is_allowed() const noexcept {
            return is_loaded && !is_blocked && check_result != PluginCheckResult::Blocked;
        }
    };
    
    // ============================================================================
    /// <summary>
    /// Callback для событий overlay
    /// </summary>
    using OverlayEventCallback = std::function<void(OverlayState old_state, OverlayState new_state)>;
    
    // ============================================================================
    /// <summary>
    /// Callback для проверки плагина перед загрузкой
    /// </summary>
    using PluginCheckCallback = std::function<PluginCheckResult(const PluginInfo& info)>;
    
} // namespace nexus::overlay
