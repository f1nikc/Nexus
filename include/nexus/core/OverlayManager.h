#pragma once
/**
 * @file OverlayManager.h
 * @brief Менеджер ImGui Overlay для GTA:SA DirectX 9 (Stage 3)
 * 
 * АРХИТЕКТУРА:
 * 
 * GTA:SA рендерит через IDirect3DDevice9. Мы перехватываем:
 * 1. Present() — вызывается каждый кадр ПОСЛЕ рендеринга игры
 * 2. Reset() — вызывается при изменении окна/полноэкранного режима
 * 
 * В Present() мы:
 * - Инициализируем ImGui (первый вызов)
 * - Начинаем новый кадр ImGui
 * - Рендерим окна отладки (сеть, диалоги, плагины)
 * - Рендерим ImGui поверх игры
 * 
 * ПЕРЕХВАТ (Hook Method):
 * - Находим vtable IDirect3DDevice9
 * - Заменяем Present/Reset на наши функции (MinHook)
 * - Вызываем оригинальные функции после нашего кода
 * 
 * ImGui ИНИЦИАЛИЗАЦИЯ:
 * - Создаём контекст ImGui
 * - Инициализируем backend для DirectX 9 (ImGui_ImplDX9_Init)
 * - Загружаем шрифты (с поддержкой кириллицы)
 * 
 * @author SAMP-NEXUS Team
 * @date 2025
 */

#include "OverlayTypes.h"
#include <cstdint>
#include <atomic>
#include <string>
#include <vector>
#include <array>
#include <functional>

// Forward declarations
struct IDirect3DDevice9;
struct IDirect3DVertexBuffer9;
struct ImFont;

namespace nexus::net
{
    // Forward declarations из Stage 1/2
    class NexusNet;
    class DialogManager;
}

namespace nexus::overlay
{
    // Forward declaration
    class PluginManager;
    
    // ============================================================================
    /// <summary>
    /// OverlayManager — Singleton
    /// Управляет ImGui overlay поверх GTA:SA
    /// </summary>
    class OverlayManager
    {
    public:
        // ========================================================================
        // Singleton
        // ========================================================================
        
        /// Получить единственный экземпляр
        static OverlayManager& instance();
        
        /// Конструктор / Деструктор
        OverlayManager();
        ~OverlayManager();
        
        // Запрещаем копирование/перемещение
        OverlayManager(const OverlayManager&) = delete;
        OverlayManager& operator=(const OverlayManager&) = delete;
        OverlayManager(OverlayManager&&) = delete;
        OverlayManager& operator=(OverlayManager&&) = delete;
        
        // ========================================================================
        // Lifecycle
        // ========================================================================
        
        /// <summary>
        /// Инициализировать OverlayManager
        /// Вызывается ПОСЛЕ создания DirectX 9 устройства
        /// 
        /// @param config Конфигурация overlay
        /// @return true при успешной инициализации
        /// </summary>
        bool create(const OverlayConfig& config = OverlayConfig{});
        
        /// <summary>
        /// Освободить ресурсы
        /// Вызывается перед выходом из игры
        /// </summary>
        void destroy();
        
        /// Проверить инициализирован ли менеджер
        [[nodiscard]] bool is_initialized() const noexcept { return m_initialized; }
        
        // ========================================================================
        // D3D9 Hooks (вызываются из hook функций)
        // ========================================================================
        
        /// <summary>
        /// Вызывается из перехваченного IDirect3DDevice9::Present()
        /// 
        /// ЭТО ГЛАВНАЯ ФУНКЦИЯ рендеринга overlay.
        /// Она вызывается КАЖДЫЙ КАДР после рендеринга игры.
        /// 
        /// Логика:
        /// 1. Если первый вызов — инициализируем ImGui
        /// 2. Начинаем новый кадр ImGui
        /// 3. Проверяем клавишу переключения overlay (F4)
        /// 4. Если overlay видим — рендерим окна отладки
        /// 5. Рендерим ImGui поверх игры
        /// 6. Вызываем оригинальный Present()
        /// 
        /// @param device IDirect3DDevice9 устройство GTA:SA
        /// </summary>
        void OnPresent(IDirect3DDevice9* device);
        
        /// <summary>
        /// Вызывается из перехваченного IDirect3DDevice9::Reset()
        /// 
        /// Reset() вызывается когда:
        /// - Игрок меняет разрешение экрана
        /// - Переключается окно/полноэкранный режим
        /// - GTA теряет фокус окна
        /// 
        /// Нам нужно:
        /// 1. Вызвать ImGui_ImplDX9_InvalidateDeviceObjects()
        /// 2. Вызвать оригинальный Reset()
        /// 3. Вызвать ImGui_ImplDX9_CreateDeviceObjects()
        /// 
        /// @param device IDirect3DDevice9 устройство
        /// @param params Параметры сброса (D3DPRESENT_PARAMETERS)
        /// @return HRESULT оригинального Reset()
        /// </summary>
        long OnReset(IDirect3DDevice9* device, void* params);
        
        // ========================================================================
        // Состояние overlay
        // ========================================================================
        
        /// Текущее состояние overlay
        [[nodiscard]] OverlayState state() const noexcept { return m_state; }
        
        /// Видим ли overlay
        [[nodiscard]] bool is_visible() const noexcept { return m_state != OverlayState::Hidden; }
        
        /// Обрабатывает ли overlay ввод (мышь/клавиатура)
        [[nodiscard]] bool is_capturing_input() const noexcept { return m_state == OverlayState::Visible; }
        
        /// Переключить состояние overlay (Hidden ↔ Visible)
        void toggle();
        
        /// Установить состояние overlay
        void set_state(OverlayState new_state);
        
        // ========================================================================
        // Debug Windows (настраиваемые)
        // ========================================================================
        
        /// Включить/выключить окно отладки
        void set_debug_window_visible(DebugWindowType type, bool visible);
        
        /// Проверить видимо ли окно отладки
        [[nodiscard]] bool is_debug_window_visible(DebugWindowType type) const;
        
        // ========================================================================
        // Callbacks
        // ========================================================================
        
        /// Установить callback событий overlay
        void set_event_callback(OverlayEventCallback cb) { m_event_callback = std::move(cb); }
        
        // ========================================================================
        // Рендеринг ImGui (внутренние методы, вызываются из OnPresent)
        // ========================================================================
        
        /// <summary>
        /// Инициализировать ImGui (вызывается при первом OnPresent)
        /// </summary>
        bool InitializeImGui(IDirect3DDevice9* device);
        
        /// <summary>
        /// Начать новый кадр ImGui
        /// </summary>
        void BeginImGuiFrame();
        
        /// <summary>
        /// Завершить кадр ImGui и отрендерить поверх игры
        /// </summary>
        void EndImGuiFrame(IDirect3DDevice9* device);
        
        // ========================================================================
        // Окна отладки (каждое рендерит свою статистику)
        // ========================================================================
        
        /// Окно статистики сети (NexusNet)
        void RenderNetworkStats();
        
        /// Окно статистики диалогов (DialogManager)
        void RenderDialogStats();
        
        /// Окно статуса плагинов (PluginManager)
        void RenderPluginStatus();
        
        /// Инспектор пакетов (raw данные)
        void RenderPacketInspector();
        
        /// График производительности (FPS, ping)
        void RenderPerformanceGraph();
        
        /// Консоль отладки (логи)
        void RenderConsole();
        
    private:
        // ========================================================================
        // Внутренние методы
        // ========================================================================
        
        /// Проверить нажатие клавиши переключения overlay
        void CheckToggleKey();
        
        /// Загрузить шрифт с поддержкой кириллицы
        bool LoadFont(const FontConfig& config);
        
        /// Обновить список шрифтов ImGui для поддержки кириллицы
        void SetupCyrillicGlyphRanges();
        
        // ========================================================================
        // Поля
        // ========================================================================
        
        /// Конфигурация overlay
        OverlayConfig m_config;
        
        /// Текущее состояние
        OverlayState m_state = OverlayState::Hidden;
        
        /// Флаг инициализации
        bool m_initialized = false;
        
        /// Флаг инициализации ImGui (первый вызов Present)
        bool m_imgui_initialized = false;
        
        /// IDirect3DDevice9 устройство GTA:SA
        IDirect3DDevice9* m_device = nullptr;
        
        /// Callback
        OverlayEventCallback m_event_callback;
        
        // Статистика для графиков
        std::array<float, 120> m_ping_history{};  ///< История пинга (120 значений)
        std::array<float, 120> m_fps_history{};   ///< История FPS (120 значений)
        int m_history_offset = 0;                 ///< Смещение для кольцевого буфера
        
        // Счётчики кадров
        uint64_t m_frame_count = 0;
        float m_current_fps = 0.0f;
        float m_last_fps_update_time = 0.0f;
    };
    
    // ============================================================================
    /// <summary>
    /// Глобальные hook функции (вызываются из vtable hook)
    /// 
    /// Эти функции являются "thunk" между перехваченными методами D3D9
    /// и OverlayManager. Они нужны потому что MinHook требует static функции.
    /// </summary>
    // ============================================================================
    
    /// Hook для IDirect3DDevice9::Present()
    long __fastcall Hooked_Present(IDirect3DDevice9* device, void* edx, 
                                    void* pSourceRect, void* pDestRect, 
                                    void* hDestWindowOverride, void* pDirtyRegion);
    
    /// Hook для IDirect3DDevice9::Reset()
    long __fastcall Hooked_Reset(IDirect3DDevice9* device, void* edx, void* pPresentationParameters);
    
} // namespace nexus::overlay
