#pragma once
/**
 * @file DialogTypes.h
 * @brief Типы данных и State Machine для системы диалогов (Stage 2)
 * 
 * КРИТИЧЕСКАЯ ПРОБЛЕМА, КОТОРУЮ РЕШАЕТ ЭТОТ МОДУЛЬ:
 * 
 * На современных CPU (Ryzen 5 7500F и выше) GTA:SA испытывает аномалии физики
 * при высоком FPS. При выходе из интерьеров микро-падения (micro-falling) 
 * интерпретируются оригинальным SAMP клиентом как триггер для ЗАКРЫТИЯ диалогов.
 * 
 * Сервер НЕ ЗНАЕТ что диалог был закрыт локально. Он ждёт DialogResponse (RPC 62).
 * Игрок получает "замороженные" контроли — диалог исчез, но сервер блокирует ввод.
 * 
 * РЕШЕНИЕ:
 * DialogManager реализует строгий State Machine, который:
 * 1. БЛОКИРУЕТ локальное закрытие диалога (CanCloseDialogLocally() == false)
 * 2. Разрешает закрытие ТОЛЬКО при явном действии игрока
 * 3. Синхронизирует состояние UI с сервером через ResponseAck
 * 
 * State Machine:
 *   Idle → Active → AwaitingResponseAck → Idle
 *   Active → Idle (только при DialogShow style=0 от сервера)
 * 
 * @author SAMP-NEXUS Team
 * @date 2025
 */

#include <cstdint>
#include <string>
#include <chrono>

namespace nexus::net
{
    // ============================================================================
    /// <summary>
    /// Стили диалогов SAMP 0.3.7
    /// Определяют тип отображения и поведения UI
    /// </summary>
    enum class DialogStyle : uint8_t
    {
        MSGBOX      = 0,    ///< Простое информационное окно (OK)
        INPUT       = 1,    ///< Поле ввода текста
        LIST        = 2,    ///< Список элементов (выбор одного)
        TABLIST     = 3,    ///< Список с колонками
        TABLIST_HEADERS = 4 ///< Список с заголовками колонок
    };
    
    // ============================================================================
    /// <summary>
    /// Состояния State Machine диалога
    /// 
    /// Диаграмма переходов:
    /// 
    ///     ┌─────────────────────────────────────────────┐
    ///     │                   Idle                       │
    ///     │  (Нет активного диалога)                     │
    ///     └──────────────────┬──────────────────────────┘
    ///                        │ DialogShow (RPC 63)
    ///                        ▼
    ///     ┌─────────────────────────────────────────────┐
    ///     │                  Active                      │
    ///     │  (Диалог отображается на экране)             │
    ///     └──────────────────┬──────────────────────────┘
    ///                        │ Игрок нажал кнопку
    ///                        ▼
    ///     ┌─────────────────────────────────────────────┐
    ///     │         AwaitingResponseAck                 │
    ///     │  (RPC 62 отправлен, ждём подтверждение)     │
    ///     └───────┬──────────────────────┬──────────────┘
    ///             │                      │
    ///     Новый диалог           Таймаут (5 сек)
    ///             ▼                      ▼
    ///         Active                  Idle (fallback)
    /// 
    /// ВАЖНО: Переход Active → Idle ВОЗМОЖЕН только при:
    ///   1. Сервер прислал DialogShow style=0 (Hide)
    ///   2. Таймаут ожидания ResponseAck
    ///   3. Принудительное отключение
    /// </summary>
    enum class DialogState : uint8_t
    {
        Idle,                   ///< Нет активного диалога
        Active,                 ///< Диалог отображается (владеет UI)
        AwaitingResponseAck     ///< Отправлен RPC 62, ждём подтверждения
    };
    
    // ============================================================================
    /// <summary>
    /// Причина закрытия диалога (для логирования и отладки)
    /// </summary>
    enum class DialogCloseReason : uint8_t
    {
        UserResponse,           ///< Игрок нажал кнопку (легитимное закрытие)
        ServerHide,             ///< Сервер прислал DialogShow style=0
        Timeout,                ///< Таймаут ожидания ResponseAck
        Disconnect,             ///< Отключение от сервера
        ForceClose,             ///< Принудительное закрытие (отладка)
        LocalEventBlocked       ///< Локальное событие GTA заблокировано (это ХОРОШО)
    };
    
    // ============================================================================
    /// <summary>
    /// Результат нажатия кнопки в диалоге
    /// </summary>
    enum class DialogButton : uint8_t
    {
        None    = 0,            ///< Кнопка не нажата (ESC/закрытие)
        Left    = 1,            ///< Левая кнопка (обычно "OK" / "Принять")
        Right   = 2             ///< Правая кнопка (обычно "Отмена")
    };
    
    // ============================================================================
    /// <summary>
    /// Полные данные текущего диалога
    /// Хранятся в DialogManager пока диалог активен
    /// </summary>
    struct ActiveDialog
    {
        uint16_t        id = 0;               ///< ID диалога от сервера
        DialogStyle     style = DialogStyle::MSGBOX;
        std::string     title;                 ///< Заголовок
        std::string     body;                  ///< Содержимое (\t = табуляция, \n = новая строка)
        std::string     button1;               ///< Текст кнопки 1 (левая)
        std::string     button2;               ///< Текст кнопки 2 (правая, может быть пустым)
        std::string     input_text;            ///< Текст ввода (для DialogStyle::INPUT)
        
        /// Время когда диалог был показан (для статистики и таймаутов)
        std::chrono::steady_clock::time_point shown_at;
        
        /// Количество раз сколько пытались закрыть локально (заблокировано)
        uint32_t local_close_attempts = 0;
        
        /// Проверить что диалог валидный
        [[nodiscard]] bool is_valid() const noexcept { return id != 0 || !title.empty(); }
        
        /// Проверить что это диалог с вводом текста
        [[nodiscard]] bool is_input() const noexcept { return style == DialogStyle::INPUT; }
        
        /// Проверить что это список
        [[nodiscard]] bool is_list() const noexcept { 
            return style == DialogStyle::LIST || 
                   style == DialogStyle::TABLIST || 
                   style == DialogStyle::TABLIST_HEADERS; 
        }
    };
    
    // ============================================================================
    /// <summary>
    /// Конфигурация DialogManager (настраивается при инициализации)
    /// </summary>
    struct DialogConfig
    {
        /// Таймаут ожидания ResponseAck (миллисекунды)
        /// Если сервер не подтвердил за это время — сбрасываем состояние
        uint64_t response_ack_timeout_ms = 5000;
        
        /// Максимальное количество локальных попыток закрытия
        /// После превышения — принудительно сбрасываем (защита от багов)
        uint32_t max_local_close_attempts = 50;
        
        /// Включить логирование заблокированных закрытий
        bool log_blocked_closes = true;
        
        /// Автоматически перепоказывать диалог после LocalEventBlocked
        /// (если физика GTA снова попыталась закрыть диалог)
        bool auto_reshow_on_blocked = true;
    };
    
    // ============================================================================
    /// <summary>
    /// Событие изменения состояния диалога (для UI callback)
    /// </summary>
    struct DialogEvent
    {
        DialogState     old_state;
        DialogState     new_state;
        DialogCloseReason reason;       ///< Причина (если закрытие)
        const ActiveDialog* dialog;     ///< Указатель на текущий диалог (может быть nullptr)
    };
    
} // namespace nexus::net
