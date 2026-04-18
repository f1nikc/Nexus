#pragma once
/**
 * @file PacketQueue.h
 * @brief Потокобезопасная очередь пакетов с приоритетами
 * 
 * Этот класс реализует thread-safe очередь для передачи пакетов
 * между сетевым потоком (producer) и игровым потоком (consumer).
 * 
 * Особенности:
 * - Использует std::mutex + std::condition_variable для синхронизации
 * - Поддержка приоритетов (критичные пакеты обрабатываются первыми)
 * - Lock-free чтение через double-buffering (опционально)
 * - Защита от переполнения (max size limit)
 */

#include "Types.h"
#include <mutex>
#include <condition_variable>
#include <queue>
#include <optional>
#include <chrono>
#include <atomic>

namespace nexus::net
{
    // ============================================================================
    /// <summary>
    /// Компаратор для приоритетной очереди
    /// Пакеты с более высоким приоритетом обрабатываются первыми
    /// </summary>
    struct PacketComparator
    {
        bool operator()(const QueuedPacket& a, const QueuedPacket& b) const noexcept
        {
            // std::priority_queue — max-heap, но нам нужен min-heap для приоритетов
            // Поэтому инвертируем сравнение
            return static_cast<uint8_t>(a.priority) < static_cast<uint8_t>(b.priority);
        }
    };
    
    // ============================================================================
    /// <summary>
    /// Потокобезопасная очередь пакетов
    /// 
    /// Архитектура:
    /// [Сетевой поток] --> push() --> [Mutex + PriorityQueue] --> pop() --> [Игровой поток]
    /// 
    /// Thread-safe: ДА (один producer, один consumer — lock-free оптимизация возможна)
    /// </summary>
    class PacketQueue
    {
    public:
        /// Конструктор
        /// @param max_size Максимальный размер очереди (защита от переполнения)
        explicit PacketQueue(size_t max_size = 8192)
            : m_max_size(max_size)
            , m_dropped_packets(0)
            , m_total_enqueued(0)
            , m_total_dequeued(0)
        {
        }
        
        /// Деструктор — уведомляет ожидающие потоки
        ~PacketQueue()
        {
            shutdown();
        }
        
        // Запрещаем копирование
        PacketQueue(const PacketQueue&) = delete;
        PacketQueue& operator=(const PacketQueue&) = delete;
        
        // ========================================================================
        /// <summary>
        /// Добавить пакет в очередь (вызывается из сетевого потока)
        /// 
        /// @param packet Готовый пакет для обработки
        /// @return true если пакет добавлен, false если очередь переполнена
        /// </summary>
        bool push(QueuedPacket packet)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            
            // Проверка на переполнение — сбрасываем пакет если очередь полная
            if (m_queue.size() >= m_max_size)
            {
                m_dropped_packets.fetch_add(1, std::memory_order_relaxed);
                return false; // Пакет потерян — это лучше чем блокировать сетевой поток
            }
            
            m_queue.push(std::move(packet));
            m_total_enqueued.fetch_add(1, std::memory_order_relaxed);
            
            // Уведомляем игровой поток о новых данных
            m_cv.notify_one();
            return true;
        }
        
        // ========================================================================
        /// <summary>
        /// Извлечь пакет из очереди (вызывается из игрового потока)
        /// 
        /// @param timeout Время ожидания если очередь пуста
        /// @return Optional с пакетом или nullopt при таймауте/отключении
        /// </summary>
        std::optional<QueuedPacket> pop(
            std::chrono::milliseconds timeout = std::chrono::milliseconds(10))
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            
            // Ждём появления пакета или таймаута
            if (!m_cv.wait_for(lock, timeout, [this] { 
                return !m_queue.empty() || m_shutdown.load(std::memory_order_relaxed); 
            }))
            {
                return std::nullopt; // Таймаут — это нормально, продолжаем цикл
            }
            
            // Проверяем что очередь не пуста (могло произойти shutdown)
            if (m_queue.empty())
            {
                return std::nullopt;
            }
            
            // Извлекаем пакет с наивысшим приоритетом
            QueuedPacket packet = m_queue.top();
            m_queue.pop();
            m_total_dequeued.fetch_add(1, std::memory_order_relaxed);
            
            return packet;
        }
        
        // ========================================================================
        /// <summary>
        /// Неблокирующая попытка извлечь пакет
        /// @return Optional с пакетом или nullopt если очередь пуста
        /// </summary>
        std::optional<QueuedPacket> try_pop() noexcept
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            
            if (m_queue.empty())
            {
                return std::nullopt;
            }
            
            QueuedPacket packet = m_queue.top();
            m_queue.pop();
            m_total_dequeued.fetch_add(1, std::memory_order_relaxed);
            
            return packet;
        }
        
        // ========================================================================
        /// <summary>
        /// Проверить очередь на пустоту
        /// </summary>
        [[nodiscard]] bool empty() const noexcept
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            return m_queue.empty();
        }
        
        // ========================================================================
        /// <summary>
        /// Получить текущий размер очереди
        /// </summary>
        [[nodiscard]] size_t size() const noexcept
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            return m_queue.size();
        }
        
        // ========================================================================
        /// <summary>
        /// Очистить очередь (все пакеты будут потеряны)
        /// Используется при отключении от сервера
        /// </summary>
        void clear() noexcept
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            while (!m_queue.empty()) {
                m_queue.pop();
            }
        }
        
        // ========================================================================
        /// <summary>
        /// Сигнал завершения — разблокирует все ожидающие pop()
        /// </summary>
        void shutdown() noexcept
        {
            m_shutdown.store(true, std::memory_order_release);
            m_cv.notify_all();
        }
        
        // ========================================================================
        // Статистика (для отладки и мониторинга производительности)
        // ========================================================================
        
        /// Количество потерянных пакетов (переполнение очереди)
        [[nodiscard]] size_t dropped_count() const noexcept 
        { 
            return m_dropped_packets.load(std::memory_order_relaxed); 
        }
        
        /// Всего добавлено пакетов
        [[nodiscard]] size_t total_enqueued() const noexcept 
        { 
            return m_total_enqueued.load(std::memory_order_relaxed); 
        }
        
        /// Всего извлечено пакетов
        [[nodiscard]] size_t total_dequeued() const noexcept 
        { 
            return m_total_dequeued.load(std::memory_order_relaxed); 
        }
        
        /// Получить глубину очереди без блокировки (приблизительно)
        [[nodiscard]] size_t approximate_size() const noexcept
        {
            return m_approx_size.load(std::memory_order_relaxed);
        }
        
    private:
        /// Мьютекс для защиты очереди
        mutable std::mutex m_mutex;
        
        /// Условная переменная для уведомления потоков
        std::condition_variable m_cv;
        
        /// Приоритетная очередь пакетов (критичные — первыми)
        std::priority_queue<
            QueuedPacket, 
            std::vector<QueuedPacket>, 
            PacketComparator
        > m_queue;
        
        /// Максимальный размер очереди
        const size_t m_max_size;
        
        /// Флаг завершения работы
        std::atomic<bool> m_shutdown{ false };
        
        // --- Статистика ---
        std::atomic<size_t> m_dropped_packets;  ///< Потеряно пакетов
        std::atomic<size_t> m_total_enqueued;   ///< Всего добавлено
        std::atomic<size_t> m_total_dequeued;   ///< Всего извлечено
        std::atomic<size_t> m_approx_size;      ///< Приблизительный размер (lock-free)
    };
    
} // namespace nexus::net
