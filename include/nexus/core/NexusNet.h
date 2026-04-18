#pragma once
/**
 * @file NexusNet.h
 * @brief Главное сетевое ядро SAMP-NEXUS CORE
 * 
 * Архитектура:
 * 
 *  [SLikeNet/RakNet] --> [Сетевой поток] --> [PacketQueue] --> [Игровой поток]
 *         ↑                    ↓                     ↓
 *         └────── callbacks ───┘              ProcessPackets()
 *                                                    ↓
 *                                            [DialogManager]
 *                                            [PacketProcessor]
 * 
 * Ключевые принципы:
 * 1. Сетевой код НЕ блокирует основной игровой цикл
 * 2. Пакеты передаются через thread-safe очередь
 * 3. Handshake система предотвращает "невидимые диалоги" (Stage 2)
 * 4. Полная бинарная совместимость с SAMP 0.3.7 (R1/R3)
 * 
 * @author SAMP-NEXUS Team
 * @date 2025
 */

#include "Types.h"
#include "PacketQueue.h"
#include "DialogManager.h"
#include "PacketProcessor.h"

#include <thread>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Forward declarations — SLikeNet (форк RakNet)
// В реальном проекте: #include <SLikeNet/RakPeerInterface.h>
namespace RAKNET_NAMESPACE
{
    class RakPeerInterface;
    struct Packet;
    struct RPCParameters;
}

namespace nexus::net
{
    // ============================================================================
    // Callback-типы для уведомления внешних систем
    // ============================================================================
    
    /// Callback для событий подключения
    using ConnectionCallback = std::function<void(ConnectionState old_state, ConnectionState new_state)>;
    
    /// Callback для обработки RPC пакетов
    using RPCCallback = std::function<void(SampRPC rpc_id, const uint8_t* data, size_t size)>;
    
    /// Callback для сетевых событий (статистика, ошибки)
    using EventCallback = std::function<void(NetworkEvent event, const std::string& message)>;
    
    // ============================================================================
    /// <summary>
    /// Главный класс сетевого ядра NexusNet
    /// 
    /// Управление жизненным циклом:
    /// 1. create()    — инициализация SLikeNet
    /// 2. connect()   — подключение к серверу + запуск сетевого потока
    /// 3. update()    — вызов из игрового потока для обработки пакетов
    /// 4. disconnect() — отключение + остановка потоков
    /// 5. destroy()   — освобождение ресурсов
    /// 
    /// Thread Safety:
    /// - create/connect/disconnect/destroy: вызываются ТОЛЬКО из основного потока
    /// - update(): вызывается из игрового потока (обычно main thread)
    /// - internal network thread: работает параллельно
    /// </summary>
    class NexusNet
    {
    public:
        // ========================================================================
        // Singleton / Lifecycle
        // ========================================================================
        
        /// Получить единственный экземпляр (Singleton)
        static NexusNet& instance();
        
        /// Конструктор
        NexusNet();
        
        /// Деструктор — вызывает destroy()
        ~NexusNet();
        
        // Запрещаем копирование и перемещение
        NexusNet(const NexusNet&) = delete;
        NexusNet& operator=(const NexusNet&) = delete;
        NexusNet(NexusNet&&) = delete;
        NexusNet& operator=(NexusNet&&) = delete;
        
        // ========================================================================
        /// <summary>
        /// Инициализировать сетевое ядро
        /// Вызывается ОДИН раз при старте приложения
        /// 
        /// @param max_packet_queue_size Максимальный размер очереди пакетов
        /// @return true при успешной инициализации
        /// </summary>
        bool create(size_t max_packet_queue_size = 8192);
        
        /// <summary>
        /// Подключиться к SAMP серверу
        /// Запускает сетевой поток обработки пакетов
        /// 
        /// @param server_info Информация о сервере для подключения
        /// @return true если подключение начато (статус нужно проверять через callback)
        /// </summary>
        bool connect(const ServerInfo& server_info);
        
        /// <summary>
        /// Отключиться от сервера
        /// Останавливает сетевой поток и очищает очередь
        /// 
        /// @param graceful Если true — отправляет пакет отключения серверу
        /// </summary>
        void disconnect(bool graceful = true);
        
        /// <summary>
        /// Полностью освободить ресурсы
        /// Вызывается при выходе из приложения
        /// </summary>
        void destroy();
        
        // ========================================================================
        // Игровой цикл (вызывается из main thread / game thread)
        // ========================================================================
        
        /// <summary>
        /// Обработать входящие пакеты из очереди
        /// 
        /// ЭТО КЛЮЧЕВОЙ МЕТОД для игрового потока.
        /// Он извлекает пакеты из очереди и передаёт их в callbacks.
        /// 
        /// Рекомендуется вызывать каждый кадр (или фиксированный интервал).
        /// 
        /// @return Количество обработанных пакетов
        /// </summary>
        size_t ProcessPackets();
        
        /// <summary>
        /// Обновить состояние DialogManager (вызывается каждый кадр)
        /// Проверяет таймаут ResponseAck и сбрасывает при необходимости
        /// </summary>
        void UpdateDialogs();
        
        /// <summary>
        /// Отправить пакет на сервер (синхронно)
        /// 
        /// @param data Указатель на данные пакета
        /// @param size Размер данных в байтах
        /// @param priority Приоритет отправки (RakNet)
        /// @return true если пакет отправлен
        /// </summary>
        bool Send(const uint8_t* data, size_t size);
        
        /// <summary>
        /// Отправить RPC на сервер
        /// 
        /// @param rpc_id Идентификатор RPC (SampRPC enum)
        /// @param data Данные RPC
        /// @param size Размер данных
        /// @return true если RPC отправлен
        /// </summary>
        bool SendRPC(SampRPC rpc_id, const uint8_t* data, size_t size);
        
        // ========================================================================
        // Callbacks
        // ========================================================================
        
        /// Установить callback для смены состояния подключения
        void set_connection_callback(ConnectionCallback cb) { m_conn_callback = std::move(cb); }
        
        /// Установить callback для RPC пакетов
        void set_rpc_callback(RPCCallback cb) { m_rpc_callback = std::move(cb); }
        
        /// Установить callback для сетевых событий
        void set_event_callback(EventCallback cb) { m_event_callback = std::move(cb); }
        
        // ========================================================================
        // Status & Stats
        // ========================================================================
        
        /// Текущее состояние подключения
        [[nodiscard]] ConnectionState connection_state() const noexcept { return m_state.load(std::memory_order_acquire); }
        
        /// Подключено ли к серверу
        [[nodiscard]] bool is_connected() const noexcept;
        
        /// Завершён ли handshake
        [[nodiscard]] bool is_initialized() const noexcept;
        
        /// Получить информацию о сервере
        [[nodiscard]] const ServerInfo& server_info() const noexcept { return m_server_info; }
        
        /// Получить статистику очереди пакетов
        [[nodiscard]] const PacketQueue& packet_queue() const noexcept { return *m_packet_queue; }
        
        /// Получить менеджер диалогов (Stage 2)
        [[nodiscard]] DialogManager& dialogs() noexcept { return m_dialog_manager; }
        [[nodiscard]] const DialogManager& dialogs() const noexcept { return m_dialog_manager; }
        
        /// Получить обработчик пакетов
        [[nodiscard]] PacketProcessor& processor() noexcept { return m_packet_processor; }
        [[nodiscard]] const PacketProcessor& processor() const noexcept { return m_packet_processor; }
        
        /// Пинг до сервера (в миллисекундах)
        [[nodiscard]] uint32_t ping() const noexcept;
        
        /// Потеря пакетов (процент)
        [[nodiscard]] float packet_loss_percent() const;
        
    private:
        // ========================================================================
        // Внутренний сетевой поток
        // ========================================================================
        
        /// <summary>
        /// Главная функция сетевого потока
        /// Работает пока не будет вызван shutdown
        /// </summary>
        void NetworkThreadMain();
        
        /// <summary>
        /// Обработать входящий пакет из SLikeNet
        /// Вызывается внутри сетевого потока
        /// </summary>
        void HandlePacket(RAKNET_NAMESPACE::Packet* packet);
        
        /// <summary>
        /// Распознать RPC пакет и вызвать callback
        /// </summary>
        void HandleRPCPacket(RAKNET_NAMESPACE::Packet* packet);
        
        /// <summary>
        /// Обработать пакет инициализации сервера
        /// Ключевой метод для Stage 2 (Dialog Handshake)
        /// </summary>
        void HandleServerInit(RAKNET_NAMESPACE::Packet* packet);
        
        /// <summary>
        /// Установить новое состояние подключения
        /// Вызывает callback если состояние изменилось
        /// </summary>
        void SetState(ConnectionState new_state);
        
        /// <summary>
        /// Внутренний метод отправки пакета
        /// </summary>
        bool InternalSend(const uint8_t* data, size_t size);
        
        // ========================================================================
        // Поля класса
        // ========================================================================
        
        /// SLikeNet peer — основной объект для сетевого взаимодействия
        RAKNET_NAMESPACE::RakPeerInterface* m_peer;
        
        /// Потокобезопасная очередь пакетов
        std::unique_ptr<PacketQueue> m_packet_queue;
        
        /// Менеджер диалогов (Stage 2: Dialog Handshake State Machine)
        DialogManager m_dialog_manager;
        
        /// Обработчик RPC пакетов
        PacketProcessor m_packet_processor;
        
        /// Сетевой поток обработки пакетов
        std::thread m_network_thread;
        
        /// Флаг завершения работы (atomic для cross-thread visibility)
        std::atomic<bool> m_shutdown{ false };
        
        /// Текущее состояние подключения
        std::atomic<ConnectionState> m_state{ ConnectionState::Idle };
        
        /// Информация о подключении
        ServerInfo m_server_info;
        
        // Callbacks
        ConnectionCallback m_conn_callback;
        RPCCallback         m_rpc_callback;
        EventCallback       m_event_callback;
        
        // Статистика
        mutable std::atomic<uint32_t> m_ping_ms{ 0 };
        mutable std::atomic<uint64_t> m_packets_received{ 0 };
        mutable std::atomic<uint64_t> m_packets_sent{ 0 };
        
        // ID для SLikeNet (если используется RPC mapping)
        uint8_t m_rpc_id_map[256] = {};
        
        // Флаг: инициализирован ли экземпляр
        bool m_initialized = false;
    };
    
} // namespace nexus::net
