/**
 * @file DialogManager.cpp
 * @brief Реализация State Machine для диалогов (Stage 2: Dialog Handshake)
 * 
 * ЭТОТ ФАЙЛ РЕШАЕТ КРИТИЧЕСКИЙ БАГ "НЕВИДИМЫХ ДИАЛОГОВ"
 * 
 * Механика бага:
 * 1. Игрок выходит из интерьера в GTA:SA
 * 2. На высоком FPS (Ryzen 5 7500F+) происходит микро-падение (micro-falling)
 * 3. Оригинальный SAMP клиент интерпретирует это как триггер ЗАКРЫТИЯ диалога
 * 4. Сервер НЕ ЗНАЕТ о локальном закрытии
 * 5. Сервер ждёт DialogResponse (RPC 62) → блокирует контроли игрока
 * 6. Игрок видит "замороженный" геймплей без диалога
 * 
 * Решение в этом файле:
 * - CanCloseDialogLocally() → ВСЕГДА false при Active/AwaitingResponseAck
 * - OnLocalCloseAttempt() → логирует и ПЕРЕПОКАЗЫВАЕТ диалог
 * - OnPlayerResponse() → отправляет RPC 62 → переходит в AwaitingResponseAck
 * - Update() → проверяет таймаут → fallback в Idle если сервер не ответил
 */

#include "nexus/core/DialogManager.h"
#include "nexus/core/DialogTypes.h"
#include <iostream>
#include <chrono>

using namespace nexus::net;

// ============================================================================
// Singleton
// ============================================================================
DialogManager& DialogManager::instance()
{
    static DialogManager instance;
    return instance;
}

// ============================================================================
DialogManager::DialogManager() = default;

DialogManager::~DialogManager()
{
    destroy();
}

// ============================================================================
void DialogManager::create(const DialogConfig& config)
{
    if (m_initialized)
    {
        return; // Уже инициализировано
    }
    
    m_config = config;
    m_state = DialogState::Idle;
    m_initialized = true;
    
    if (m_event_callback)
    {
        DialogEvent event;
        event.old_state = DialogState::Idle;
        event.new_state = DialogState::Idle;
        event.reason = DialogCloseReason::UserResponse;
        event.dialog = nullptr;
        m_event_callback(event);
    }
}

// ============================================================================
void DialogManager::destroy()
{
    if (!m_initialized)
    {
        return;
    }
    
    // Принудительно сбрасываем состояние
    ForceReset(DialogCloseReason::Disconnect);
    m_initialized = false;
}

// ============================================================================
// КРИТИЧЕСКИЙ МЕТОД — ОСНОВНАЯ ЗАЩИТА ОТ "НЕВИДИМЫХ ДИАЛОГОВ"
// ============================================================================
bool DialogManager::CanCloseDialogLocally() const noexcept
{
    // ========================================================================
    // ЛОГИКА:
    // 
    // Если State Machine в состоянии Active или AwaitingResponseAck,
    // мы ЗАПРЕЩАЕМ любое локальное закрытие диалога.
    //
    // Это блокирует оригинальный SAMP код от:
    // - Закрытия при микро-падении (micro-falling)
    // - Закрытия при нажатии ESC/BACKSPACE
    // - Закрытия при любых локальных событиях GTA
    //
    // Диалог может быть закрыт ТОЛЬКО через:
    // 1. OnPlayerResponse() — игрок нажал кнопку → RPC 62
    // 2. HideDialogByServer() — сервер прислал style=0
    // 3. ForceReset() — принудительный сброс (отладка)
    // 4. Update() — таймаут ResponseAck
    // ========================================================================
    
    if (!m_initialized)
    {
        return true; // Не инициализировано — разрешаем (диалога нет)
    }
    
    // Active и AwaitingResponseAck — БЛОКИРУЕМ
    // Idle — разрешаем (диалога нет, закрывать нечего)
    return m_state == DialogState::Idle;
}

// ============================================================================
void DialogManager::OnLocalCloseAttempt()
{
    if (!m_initialized)
    {
        return;
    }
    
    // ========================================================================
    // ЭТОТ МЕТОД ВЫЗЫВАЕТСЯ КОГДА:
    // - GTA пытается закрыть диалог из-за микро-падения
    // - Игрок нажал ESC/BACKSPACE
    // - Любое локальное событие пытается закрыть диалог
    // 
    // МЫ:
    // 1. Логируем попытку (для отладки и статистики)
    // 2. Инкрементируем счётчик
    // 3. Перепоказываем диалог (если включено в конфиге)
    // 4. НЕ меняем состояние State Machine!
    // ========================================================================
    
    if (m_state == DialogState::Idle)
    {
        // Нет активного диалога — игнорируем
        return;
    }
    
    m_current_dialog.local_close_attempts++;
    m_blocked_close_count.fetch_add(1, std::memory_order_relaxed);
    
    // Логируем (если включено)
    if (m_config.log_blocked_closes)
    {
        std::cout << "[DialogManager] Local close attempt blocked! "
                  << "Dialog ID: " << m_current_dialog.id
                  << ", Attempts: " << m_current_dialog.local_close_attempts
                  << ", State: " << static_cast<int>(m_state) << "\n";
    }
    
    // Проверяем максимум попыток (защита от багов)
    if (m_current_dialog.local_close_attempts >= m_config.max_local_close_attempts)
    {
        std::cerr << "[DialogManager] Max local close attempts reached! "
                  << "Forcing reset. Dialog ID: " << m_current_dialog.id << "\n";
        
        ForceReset(DialogCloseReason::Timeout);
        return;
    }
    
    // Перепоказываем диалог (если включено)
    if (m_config.auto_reshow_on_blocked)
    {
        // Эмитим событие для UI — перепоказать диалог
        if (m_event_callback)
        {
            DialogEvent event;
            event.old_state = m_state;
            event.new_state = m_state; // Состояние не изменилось
            event.reason = DialogCloseReason::LocalEventBlocked;
            event.dialog = &m_current_dialog;
            m_event_callback(event);
        }
    }
}

// ============================================================================
bool DialogManager::ShowDialog(const ActiveDialog& dialog)
{
    if (!m_initialized)
    {
        return false;
    }
    
    // ========================================================================
    // ЛОГИКА ПОКАЗА ДИАЛОГА:
    // 
    // Переходы состояния:
    // - Idle → Active (обычный случай — первый диалог)
    // - Active → Active (сервер заменил текущий диалог новым)
    // - AwaitingResponseAck → Active (сервер прислал новый диалог 
    //   до получения ответа — отменяем ожидание)
    // ========================================================================
    
    DialogState old_state = m_state;
    
    // Сохраняем диалог
    m_current_dialog = dialog;
    m_current_dialog.shown_at = std::chrono::steady_clock::now();
    m_current_dialog.local_close_attempts = 0;
    
    // Меняем состояние
    SetState(DialogState::Active, DialogCloseReason::UserResponse);
    
    // Статистика
    m_dialogs_shown_count.fetch_add(1, std::memory_order_relaxed);
    
    if (m_event_callback)
    {
        DialogEvent event;
        event.old_state = old_state;
        event.new_state = DialogState::Active;
        event.reason = DialogCloseReason::UserResponse;
        event.dialog = &m_current_dialog;
        m_event_callback(event);
    }
    
    return true;
}

// ============================================================================
void DialogManager::HideDialogByServer()
{
    if (!m_initialized)
    {
        return;
    }
    
    // ========================================================================
    // ЭТО ЕДИНСТВЕННЫЙ СПОСОБ скрыть диалог БЕЗ действия игрока
    // 
    // Вызывается когда:
    // - Сервер прислал DialogShow style=0 (пустой/скрывающий диалог)
    // - Сервер явно хочет закрыть текущий диалог
    // 
    // Переход: Active/AwaitingResponseAck → Idle
    // ========================================================================
    
    if (m_state == DialogState::Idle)
    {
        return; // Уже в Idle
    }
    
    DialogState old_state = m_state;
    SetState(DialogState::Idle, DialogCloseReason::ServerHide);
    ResetCurrentDialog();
    
    if (m_event_callback)
    {
        DialogEvent event;
        event.old_state = old_state;
        event.new_state = DialogState::Idle;
        event.reason = DialogCloseReason::ServerHide;
        event.dialog = nullptr;
        m_event_callback(event);
    }
}

// ============================================================================
bool DialogManager::OnPlayerResponse(
    DialogButton button, 
    int32_t listitem, 
    const std::string& input_text)
{
    if (!m_initialized)
    {
        return false;
    }
    
    // ========================================================================
    // ИГРОК НАЖАЛ КНОПКУ — ОТПРАВЛЯЕМ ОТВЕТ НА СЕРВЕР
    // 
    // Переход: Active → AwaitingResponseAck
    // 
    // Шаги:
    // 1. Проверяем что диалог активен
    // 2. Вызываем DialogResponseSender для отправки RPC 62
    // 3. Запускаем таймер ожидания ResponseAck
    // 4. Меняем состояние на AwaitingResponseAck
    // ========================================================================
    
    if (m_state != DialogState::Active)
    {
        // Нет активного диалога для ответа
        return false;
    }
    
    // Формируем button_id для RPC 62
    uint8_t button_id = static_cast<uint8_t>(button);
    
    // Отправляем RPC 62 на сервер
    if (m_response_sender)
    {
        m_response_sender(
            m_current_dialog.id,
            button_id,
            listitem,
            input_text
        );
    }
    else
    {
        std::cerr << "[DialogManager] No DialogResponseSender set! "
                  << "RPC 62 will NOT be sent.\n";
    }
    
    // Запускаем таймер
    m_response_sent_at = std::chrono::steady_clock::now();
    
    // Меняем состояние
    DialogState old_state = m_state;
    SetState(DialogState::AwaitingResponseAck, DialogCloseReason::UserResponse);
    
    // Статистика
    m_successful_responses_count.fetch_add(1, std::memory_order_relaxed);
    
    if (m_event_callback)
    {
        DialogEvent event;
        event.old_state = old_state;
        event.new_state = DialogState::AwaitingResponseAck;
        event.reason = DialogCloseReason::UserResponse;
        event.dialog = &m_current_dialog;
        m_event_callback(event);
    }
    
    return true;
}

// ============================================================================
bool DialogManager::Update()
{
    if (!m_initialized)
    {
        return false;
    }
    
    // ========================================================================
    // ВЫЗЫВАЕТСЯ КАЖДЫЙ КАДР из игрового цикла
    // 
    // Проверяет:
    // 1. Таймаут ResponseAck — если истёк, сбрасывает в Idle
    //    (сервер не ответил за 5 секунд — fallback)
    // 2. Максимальное количество локальных попыток закрытия (в OnLocalCloseAttempt)
    // ========================================================================
    
    bool state_changed = false;
    
    // Проверяем таймаут ResponseAck
    if (m_state == DialogState::AwaitingResponseAck)
    {
        if (IsAckTimedOut())
        {
            // ТАЙМАУТ! Сервер не подтвердил за 5 секунд
            // Сбрасываем в Idle чтобы игрок не остался "замороженным"
            
            std::cerr << "[DialogManager] ResponseAck TIMEOUT! "
                      << "Server did not confirm dialog response within "
                      << m_config.response_ack_timeout_ms << "ms. "
                      << "Dialog ID: " << m_current_dialog.id << "\n";
            
            DialogState old_state = m_state;
            SetState(DialogState::Idle, DialogCloseReason::Timeout);
            ResetCurrentDialog();
            state_changed = true;
            
            m_ack_timeout_count.fetch_add(1, std::memory_order_relaxed);
            
            if (m_event_callback)
            {
                DialogEvent event;
                event.old_state = old_state;
                event.new_state = DialogState::Idle;
                event.reason = DialogCloseReason::Timeout;
                event.dialog = nullptr;
                m_event_callback(event);
            }
        }
    }
    
    return state_changed;
}

// ============================================================================
void DialogManager::ForceReset(DialogCloseReason reason)
{
    if (!m_initialized)
    {
        return;
    }
    
    DialogState old_state = m_state;
    SetState(DialogState::Idle, reason);
    ResetCurrentDialog();
    
    if (m_event_callback)
    {
        DialogEvent event;
        event.old_state = old_state;
        event.new_state = DialogState::Idle;
        event.reason = reason;
        event.dialog = nullptr;
        m_event_callback(event);
    }
}

// ============================================================================
// Status & Queries
// ============================================================================

bool DialogManager::is_dialog_active() const noexcept
{
    return m_state == DialogState::Active || 
           m_state == DialogState::AwaitingResponseAck;
}

std::optional<ActiveDialog> DialogManager::current_dialog() const noexcept
{
    if (is_dialog_active() && m_current_dialog.is_valid())
    {
        return m_current_dialog;
    }
    return std::nullopt;
}

bool DialogManager::is_awaiting_ack() const noexcept
{
    return m_state == DialogState::AwaitingResponseAck;
}

uint64_t DialogManager::time_until_ack_timeout_ms() const
{
    if (m_state != DialogState::AwaitingResponseAck)
    {
        return 0;
    }
    
    auto elapsed = std::chrono::steady_clock::now() - m_response_sent_at;
    auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    
    if (elapsed_ms >= static_cast<int64_t>(m_config.response_ack_timeout_ms))
    {
        return 0; // Уже истёк
    }
    
    return m_config.response_ack_timeout_ms - static_cast<uint64_t>(elapsed_ms);
}

// ============================================================================
// ВНУТРЕННИЕ МЕТОДЫ
// ============================================================================

void DialogManager::SetState(DialogState new_state, DialogCloseReason reason)
{
    m_state = new_state;
    // Callback вызывается из EmitEvent или напрямую в вызывающих методах
}

void DialogManager::EmitEvent(DialogState old_state, DialogState new_state, DialogCloseReason reason)
{
    if (!m_event_callback) return;
    
    DialogEvent event;
    event.old_state = old_state;
    event.new_state = new_state;
    event.reason = reason;
    event.dialog = (is_dialog_active() && m_current_dialog.is_valid()) ? &m_current_dialog : nullptr;
    
    m_event_callback(event);
}

void DialogManager::ResetCurrentDialog()
{
    m_current_dialog = ActiveDialog{};
}

bool DialogManager::IsAckTimedOut() const
{
    if (m_state != DialogState::AwaitingResponseAck)
    {
        return false;
    }
    
    auto elapsed = std::chrono::steady_clock::now() - m_response_sent_at;
    auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    
    return elapsed_ms >= static_cast<int64_t>(m_config.response_ack_timeout_ms);
}
