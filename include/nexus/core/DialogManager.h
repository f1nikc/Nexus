#pragma once
/**
 * @file DialogManager.h
 * @brief Менеджер диалогов с State Machine (Stage 2: Dialog Handshake)
 * 
 * КРИТИЧЕСКАЯ ЗАДАЧА:
 * Предотвратить баг "невидимых диалогов" на Trinity RP и аналогичных серверах.
 * 
 * ПРОБЛЕМА:
 * При высоком FPS на современных CPU (Ryzen 5 7500F + DDR5) GTA:SA испытывает
 * аномалии физики. При выходе из интерьеров происходят микро-падения (micro-falling),
 * которые оригинальный SAMP клиент интерпретирует как триггер для ЗАКРЫТИЯ диалогов.
 * 
 * Сервер НЕ ЗНАЕТ о локальном закрытии → ждёт DialogResponse → блокирует контроли.
 * 
 * РЕШЕНИЕ:
 * DialogManager реализует строгий State Machine с блокировкой локальных событий:
 * 
 * 1. CanCloseDialogLocally() — ВОЗВРАЩАЕТ FALSE всегда, пока Active/AwaitingResponseAck
 *    Это блокирует оригинальный SAMP код от закрытия диалога
 * 
 * 2. Диалог закрывается ТОЛЬКО при:
 *    a) Игрок нажал кнопку → отправлен RPC 62 → переход в AwaitingResponseAck
 *    b) Сервер прислал DialogShow style=0 (Hide) → переход в Idle
 *    c) Таймаут ожидания ResponseAck → fallback в Idle
 * 
 * 3. OnLocalCloseAttempt() — вызывается когда GTA пытается закрыть диалог
 *    Логирует попытку, инкрементирует счётчик, ПЕРЕПОКАЗЫВАЕТ диалог
 * 
 * ИНТЕГРАЦИЯ С ИГРОВЫМ ЦИКЛОМ:
 * 
 * ```cpp
 * // В hook функции закрытия диалога GTA/SAMP:
 * bool __fastcall Hooked_CloseDialog(void* this_ptr, void* edx) {
 *     if (!DialogManager::instance().CanCloseDialogLocally()) {
 *         DialogManager::instance().OnLocalCloseAttempt();
 *         return false; // БЛОКИРУЕМ!
 *     }
 *     return Original_CloseDialog(this_ptr, edx);
 * }
 * 
 * // В игровом цикле — проверка таймаутов
 * void GameLoop() {
 *     DialogManager::instance().Update(); // Проверка таймаута ResponseAck
 * }
 * ```
 * 
 * @author SAMP-NEXUS Team
 * @date 2025
 */

#include "DialogTypes.h"
#include <functional>
#include <optional>
#include <atomic>

namespace nexus::net
{
    // Callback для событий диалога (смена состояния, закрытие, etc)
    using DialogEventCallback = std::function<void(const DialogEvent& event)>;
    
    // Callback для отправки DialogResponse RPC 62 на сервер
    // Параметры: dialog_id, button_id, listitem, input_text
    using DialogResponseSender = std::function<void(uint16_t dialog_id, uint8_t button_id, int32_t listitem, const std::string& input_text)>;
    
    // ============================================================================
    /// <summary>
    /// DialogManager — Singleton
    /// Управляет жизненным циклом диалогов и блокирует локальные закрытия
    /// </summary>
    class DialogManager
    {
    public:
        // ========================================================================
        // Singleton
        // ========================================================================
        
        /// Получить единственный экземпляр
        static DialogManager& instance();
        
        /// Конструктор / Деструктор
        DialogManager();
        ~DialogManager();
        
        // Запрещаем копирование/перемещение
        DialogManager(const DialogManager&) = delete;
        DialogManager& operator=(const DialogManager&) = delete;
        DialogManager(DialogManager&&) = delete;
        DialogManager& operator=(DialogManager&&) = delete;
        
        // ========================================================================
        // Lifecycle
        // ========================================================================
        
        /// <summary>
        /// Инициализировать DialogManager
        /// Вызывается ОДИН раз при старте клиента
        /// </summary>
        void create(const DialogConfig& config = DialogConfig{});
        
        /// <summary>
        /// Полностью освободить ресурсы
        /// Сбрасывает состояние диалога в Idle
        /// </summary>
        void destroy();
        
        /// Проверить инициализирован ли менеджер
        [[nodiscard]] bool is_initialized() const noexcept { return m_initialized; }
        
        // ========================================================================
        // State Machine — Основные методы (вызываются из игрового потока)
        // ========================================================================
        
        /// <summary>
        /// КРИТИЧЕСКИЙ МЕТОД: Можно ли закрыть диалог локально?
        /// 
        /// Вызывается оригинальным SAMP кодом при попытке закрыть диалог:
        /// - Микро-падение при выходе из интерьера
        /// - Нажатие ESC/BACKSPACE
        /// - Любые локальные события GTA
        /// 
        /// @return false если диалог Active или AwaitingResponseAck
        ///         true только если Idle (нет активного диалога)
        /// 
        /// ЭТОТ МЕТОД — ОСНОВНАЯ ЗАЩИТА ОТ "НЕВИДИМЫХ ДИАЛОГОВ"
        /// </summary>
        [[nodiscard]] bool CanCloseDialogLocally() const noexcept;
        
        /// <summary>
        /// Вызывается когда GTA/SAMP пытается закрыть диалог локально
        /// 
        /// Этот метод:
        /// 1. Логирует попытку закрытия
        /// 2. Инкрементирует счётчик local_close_attempts
        /// 3. Если auto_reshow_on_blocked — перепоказывает диалог
        /// 4. НЕ меняет состояние State Machine!
        /// 
        /// ВАЖНО: Вызывается из hook функции ЗАКРЫТИЯ диалога
        /// </summary>
        void OnLocalCloseAttempt();
        
        /// <summary>
        /// Показать новый диалог (вызывается когда PacketProcessor распарсил DialogShow RPC 63)
        /// 
        /// Переход состояния:
        /// - Idle → Active (обычный случай)
        /// - Active → Active (заменяем текущий диалог новым)
        /// - AwaitingResponseAck → Active (сервер прислал новый диалог до ответа)
        /// 
        /// @param dialog Данные диалога из RPC 63
        /// @return true если диалог принят и показан
        /// </summary>
        bool ShowDialog(const ActiveDialog& dialog);
        
        /// <summary>
        /// Скрыть диалог по команде сервера (DialogShow style=0 / пустой диалог)
        /// 
        /// Переход состояния: Active → Idle
        /// 
        /// ЭТО ЕДИНСТВЕННЫЙ СПОСОБ скрыть диалог БЕЗ действия игрока
        /// </summary>
        void HideDialogByServer();
        
        /// <summary>
        /// Игрок нажал кнопку в диалоге
        /// 
        /// Переход состояния: Active → AwaitingResponseAck
        /// 
        /// Этот метод:
        /// 1. Сохраняет выбор игрока
        /// 2. Вызывает DialogResponseSender для отправки RPC 62
        /// 3. Запускает таймер ожидания ResponseAck
        /// 4. Меняет состояние на AwaitingResponseAck
        /// 
        /// @param button Нажатая кнопка (Left/Right)
        /// @param listitem Выбранный элемент списка (для DialogStyle::LIST)
        /// @param input_text Введённый текст (для DialogStyle::INPUT)
        /// @return true если ответ отправлен
        /// </summary>
        bool OnPlayerResponse(DialogButton button, int32_t listitem = -1, const std::string& input_text = "");
        
        /// <summary>
        /// Обновить состояние диалога (вызывается каждый кадр)
        /// 
        /// Проверяет:
        /// 1. Таймаут ResponseAck — если истёк, сбрасывает в Idle
        /// 2. Максимальное количество локальных попыток закрытия
        /// 
        /// @return true если состояние изменилось (таймаут)
        /// </summary>
        bool Update();
        
        /// <summary>
        /// Принудительно сбросить состояние (для отладки)
        /// 
        /// ВАЖНО: Не использовать в продакшене!
        /// Только для отладки и тестирования
        /// </summary>
        void ForceReset(DialogCloseReason reason = DialogCloseReason::ForceClose);
        
        // ========================================================================
        // Status & Queries
        // ========================================================================
        
        /// Текущее состояние State Machine
        [[nodiscard]] DialogState state() const noexcept { return m_state; }
        
        /// Есть ли активный диалог (Active или AwaitingResponseAck)
        [[nodiscard]] bool is_dialog_active() const noexcept;
        
        /// Получить текущий активный диалог
        [[nodiscard]] std::optional<ActiveDialog> current_dialog() const noexcept;
        
        /// Проверить находится ли в состоянии ожидания ResponseAck
        [[nodiscard]] bool is_awaiting_ack() const noexcept;
        
        /// Получить время оставшееся до таймаута ResponseAck (мс)
        /// Возвращает 0 если не в состоянии AwaitingResponseAck
        [[nodiscard]] uint64_t time_until_ack_timeout_ms() const;
        
        // ========================================================================
        // Callbacks
        // ========================================================================
        
        /// Установить callback для событий диалога
        void set_event_callback(DialogEventCallback cb) { m_event_callback = std::move(cb); }
        
        /// Установить отправитель DialogResponse RPC 62
        void set_response_sender(DialogResponseSender sender) { m_response_sender = std::move(sender); }
        
        // ========================================================================
        // Статистика
        // ========================================================================
        
        /// Количество заблокированных локальных закрытий
        [[nodiscard]] uint64_t blocked_close_count() const noexcept { return m_blocked_close_count; }
        
        /// Количество показанных диалогов
        [[nodiscard]] uint64_t dialogs_shown_count() const noexcept { return m_dialogs_shown_count; }
        
        /// Количество успешных ответов
        [[nodiscard]] uint64_t successful_responses_count() const noexcept { return m_successful_responses_count; }
        
        /// Количество таймаутов ResponseAck
        [[nodiscard]] uint64_t ack_timeout_count() const noexcept { return m_ack_timeout_count; }
        
    private:
        // ========================================================================
        // Внутренние методы
        // ========================================================================
        
        /// Изменить состояние и вызвать callback
        void SetState(DialogState new_state, DialogCloseReason reason = DialogCloseReason::UserResponse);
        
        /// Вызвать событие для callback
        void EmitEvent(DialogState old_state, DialogState new_state, DialogCloseReason reason);
        
        /// Сбросить текущий диалог
        void ResetCurrentDialog();
        
        /// Проверить истёк ли таймаут ResponseAck
        [[nodiscard]] bool IsAckTimedOut() const;
        
        // ========================================================================
        // Поля
        // ========================================================================
        
        /// Текущее состояние State Machine
        DialogState m_state = DialogState::Idle;
        
        /// Текущий активный диалог (заполнен только при Active/AwaitingResponseAck)
        ActiveDialog m_current_dialog;
        
        /// Конфигурация менеджера
        DialogConfig m_config;
        
        /// Время когда был отправлен DialogResponse (для таймаута)
        std::chrono::steady_clock::time_point m_response_sent_at;
        
        /// Callbacks
        DialogEventCallback   m_event_callback;
        DialogResponseSender  m_response_sender;
        
        /// Флаг инициализации
        bool m_initialized = false;
        
        // Статистика
        std::atomic<uint64_t> m_blocked_close_count{ 0 };
        std::atomic<uint64_t> m_dialogs_shown_count{ 0 };
        std::atomic<uint64_t> m_successful_responses_count{ 0 };
        std::atomic<uint64_t> m_ack_timeout_count{ 0 };
    };
    
} // namespace nexus::net
