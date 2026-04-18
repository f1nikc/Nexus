/**
 * @file NexusNet.cpp
 * @brief Реализация главного сетевого ядра NexusNet
 * 
 * Этот файл содержит всю логику асинхронной обработки пакетов:
 * - Сетевой поток (NetworkThreadMain) получает пакеты от SLikeNet
 * - Пакеты кладутся в потокобезопасную очередь (PacketQueue)
 * - Игровой поток извлекает пакеты через ProcessPackets()
 * 
 * КЛЮЧЕВОЙ ПРИНЦИП: Сетевой код НЕ блокирует игровой цикл!
 */

#include "NexusNet.h"

// SLikeNet includes (форк RakNet)
// В реальном проекте раскомментировать:
// #include <SLikeNet/RakPeerInterface.h>
// #include <SLikeNet/MessageIdentifiers.h>
// #include <SLikeNet/RakNetTypes.h>
// #include <SLikeNet/RakNetStatistics.h>

// Для совместимости используем заглушки — в реальном проекте заменить на SLikeNet
#include <cstring>
#include <chrono>
#include <vector>

// ============================================================================
// Заглушки для SLikeNet (для компиляции без реальной библиотеки)
// В реальном проекте эти классы будут из SLikeNet
// ============================================================================
namespace RAKNET_NAMESPACE
{
    struct Packet
    {
        uint8_t* data;
        uint32_t length;
        uint64_t guid;
        uint32_t systemAddress;
    };

    class RakPeerInterface
    {
    public:
        virtual ~RakPeerInterface() = default;
        virtual bool Initialize(uint16_t max_connections, uint32_t socket_port) = 0;
        virtual void Startup(uint32_t max_connections, int thread_priority) = 0;
        virtual void Connect(const char* host, uint16_t port, const char* password, int password_length) = 0;
        virtual void Shutdown(uint32_t block_time_ms) = 0;
        virtual Packet* Receive() = 0;
        virtual void DeallocatePacket(Packet* packet) = 0;
        virtual bool Send(const char* data, uint32_t length, int priority, char ordering_channel, uint64_t guid, bool broadcast) = 0;
        virtual uint32_t GetAveragePing() = 0;
        virtual float GetPacketLoss() = 0;
    };
}

// ============================================================================
// Namespace alias для удобства
// ============================================================================
using namespace nexus::net;

// ============================================================================
// Singleton
// ============================================================================
NexusNet& NexusNet::instance()
{
    static NexusNet instance;
    return instance;
}

// ============================================================================
// Конструктор / Деструктор
// ============================================================================
NexusNet::NexusNet()
    : m_peer(nullptr)
    , m_packet_queue(nullptr)
{
    // Обнуляем RPC mapping
    std::memset(m_rpc_id_map, 0, sizeof(m_rpc_id_map));
}

NexusNet::~NexusNet()
{
    destroy();
}

// ============================================================================
bool NexusNet::create(size_t max_packet_queue_size)
{
    if (m_initialized)
    {
        return true; // Уже инициализировано
    }

    // -----------------------------------------------------------------------
    // Шаг 1: Создаём SLikeNet peer
    // -----------------------------------------------------------------------
    // В реальном проекте:
    // m_peer = RAKNET_NAMESPACE::RakPeerInterface::GetInstance();
    // if (!m_peer) {
    //     m_event_callback && m_event_callback(NetworkEvent::ConnectionFailed, "Failed to create RakPeer");
    //     return false;
    // }
    // m_peer->Initialize(1, 0); // 1 соединение, динамический порт
    // m_peer->Startup(1, 0);
    
    // Заглушка для демонстрации
    m_peer = reinterpret_cast<RAKNET_NAMESPACE::RakPeerInterface*>(0x1); // Не nullptr
    
    // -----------------------------------------------------------------------
    // Шаг 2: Создаём потокобезопасную очередь пакетов
    // -----------------------------------------------------------------------
    m_packet_queue = std::make_unique<PacketQueue>(max_packet_queue_size);
    
    // -----------------------------------------------------------------------
    // Шаг 3: Инициализируем RPC mapping (SAMP 0.3.7 совместимость)
    // -----------------------------------------------------------------------
    // В SAMP RPC индексы маппятся на конкретные функции
    // Заполняем карту соответствия RPC ID -> SAMP RPC
    // Это будет расширено в Stage 2
    m_rpc_id_map[25] = static_cast<uint8_t>(SampRPC::ServerInit);
    m_rpc_id_map[63] = static_cast<uint8_t>(SampRPC::DialogShow);
    m_rpc_id_map[62] = static_cast<uint8_t>(SampRPC::DialogResponse);
    m_rpc_id_map[93] = static_cast<uint8_t>(SampRPC::ClientMessage);
    m_rpc_id_map[51] = static_cast<uint8_t>(SampRPC::ServerCommand);
    m_rpc_id_map[52] = static_cast<uint8_t>(SampRPC::Chat);
    
    // -----------------------------------------------------------------------
    // Шаг 4: Инициализируем DialogManager (Stage 2: Dialog Handshake)
    // -----------------------------------------------------------------------
    DialogConfig dialog_config;
    dialog_config.response_ack_timeout_ms = 5000;
    dialog_config.log_blocked_closes = true;
    dialog_config.auto_reshow_on_blocked = true;
    m_dialog_manager.create(dialog_config);
    
    // -----------------------------------------------------------------------
    // Шаг 5: Настраиваем PacketProcessor и связываем с DialogManager
    // -----------------------------------------------------------------------
    m_packet_processor.set_server_init_handler([this](const ServerInitData& init) {
        // ServerInit → инициализация завершена
        if (m_state.load(std::memory_order_acquire) == ConnectionState::HandshakePending)
        {
            SetState(ConnectionState::Initialized);
        }
    });
    
    m_packet_processor.set_dialog_handler([this](const DialogData& dialog) {
        // Проверяем что это "скрыть диалог" (style=0 и пустой title)
        if (dialog.title.empty() && dialog.body.empty())
        {
            m_dialog_manager.HideDialogByServer();
        }
        else
        {
            ActiveDialog active;
            active.id = dialog.dialog_id;
            active.style = static_cast<DialogStyle>(dialog.style);
            active.title = dialog.title;
            active.body = dialog.body;
            active.button1 = dialog.button1;
            active.button2 = dialog.button2;
            
            m_dialog_manager.ShowDialog(active);
        }
    });
    
    m_packet_processor.set_message_handler([](const ClientMessageData& msg) {
        // ClientMessage — просто логируем (в реальном проекте — вывод в чат)
    });
    
    // -----------------------------------------------------------------------
    // Шаг 6: Устанавливаем DialogResponseSender
    // -----------------------------------------------------------------------
    m_dialog_manager.set_response_sender([this](uint16_t dialog_id, uint8_t button_id, int32_t listitem, const std::string& input_text) {
        // Формируем RPC 62: DialogResponse
        // Формат: [DialogID: uint16] [ButtonID: uint8] [ListItem: int32] [InputLen: uint16] [Input: string]
        std::vector<uint8_t> rpc_data;
        rpc_data.reserve(2 + 1 + 4 + 2 + input_text.size());
        
        // DialogID (2 bytes)
        rpc_data.push_back(static_cast<uint8_t>(dialog_id & 0xFF));
        rpc_data.push_back(static_cast<uint8_t>((dialog_id >> 8) & 0xFF));
        
        // ButtonID (1 byte)
        rpc_data.push_back(button_id);
        
        // ListItem (4 bytes)
        rpc_data.push_back(static_cast<uint8_t>(listitem & 0xFF));
        rpc_data.push_back(static_cast<uint8_t>((listitem >> 8) & 0xFF));
        rpc_data.push_back(static_cast<uint8_t>((listitem >> 16) & 0xFF));
        rpc_data.push_back(static_cast<uint8_t>((listitem >> 24) & 0xFF));
        
        // InputLen + Input
        uint16_t input_len = static_cast<uint16_t>(input_text.size());
        rpc_data.push_back(static_cast<uint8_t>(input_len & 0xFF));
        rpc_data.push_back(static_cast<uint8_t>((input_len >> 8) & 0xFF));
        for (char c : input_text) {
            rpc_data.push_back(static_cast<uint8_t>(c));
        }
        
        // Отправляем RPC 62
        SendRPC(SampRPC::DialogResponse, rpc_data.data(), rpc_data.size());
    });
    
    m_initialized = true;
    
    if (m_event_callback)
    {
        m_event_callback(NetworkEvent::Connected, "NexusNet core initialized");
    }
    
    return true;
}

// ============================================================================
bool NexusNet::connect(const ServerInfo& server_info)
{
    if (!m_initialized)
    {
        return false; //必须先调用 create()
    }
    
    if (is_connected())
    {
        disconnect(true); // Отключаемся если уже подключены
    }
    
    // -----------------------------------------------------------------------
    // Шаг 1: Сохраняем информацию о сервере
    // -----------------------------------------------------------------------
    m_server_info = server_info;
    
    // -----------------------------------------------------------------------
    // Шаг 2: Меняем состояние на "Connecting"
    // -----------------------------------------------------------------------
    SetState(ConnectionState::Connecting);
    
    // -----------------------------------------------------------------------
    // Шаг 3: Запускаем сетевой поток ДО отправки ConnectionRequest
    // -----------------------------------------------------------------------
    m_shutdown.store(false, std::memory_order_release);
    m_network_thread = std::thread(&NexusNet::NetworkThreadMain, this);
    
    // -----------------------------------------------------------------------
    // Шаг 4: Инициируем подключение через SLikeNet
    // -----------------------------------------------------------------------
    // В реальном проекте:
    // m_peer->Connect(
    //     server_info.address.c_str(),
    //     server_info.port,
    //     server_info.password.c_str(),
    //     static_cast<int>(server_info.password.length())
    // );
    
    // -----------------------------------------------------------------------
    // Шаг 5: Отправляем ClientJoin packet (SAMP protocol)
    // -----------------------------------------------------------------------
    // Формат ClientJoin:
    // [PacketID: 0x80] [RPC ID: 29] [Nickname] [Version] [Challenge]
    // Это будет реализовано детально в Stage 2
    
    if (m_event_callback)
    {
        m_event_callback(
            NetworkEvent::Connected,
            "Connecting to " + server_info.address_string()
        );
    }
    
    return true;
}

// ============================================================================
void NexusNet::disconnect(bool graceful)
{
    if (!is_connected())
    {
        return;
    }
    
    // -----------------------------------------------------------------------
    // Шаг 1: Меняем состояние
    // -----------------------------------------------------------------------
    SetState(ConnectionState::Disconnecting);
    
    // -----------------------------------------------------------------------
    // Шаг 2: Отправляем пакет отключения (если graceful)
    // -----------------------------------------------------------------------
    if (graceful && m_peer)
    {
        // В SAMP: отправка ClientDisconnect пакета
        // Содержит: reason (quit, kick, timeout)
        static const uint8_t disconnect_packet[] = { 0x80, 0x81 }; // Заглушка
        // InternalSend(disconnect_packet, sizeof(disconnect_packet));
    }
    
    // -----------------------------------------------------------------------
    // Шаг 3: Останавливаем сетевой поток
    // -----------------------------------------------------------------------
    m_shutdown.store(true, std::memory_order_release);
    m_packet_queue->shutdown();
    
    if (m_network_thread.joinable())
    {
        // Ждём максимум 5 секунд — если поток не завершился, detach
        const auto start = std::chrono::steady_clock::now();
        while (m_network_thread.joinable())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            
            auto elapsed = std::chrono::steady_clock::now() - start;
            if (elapsed > std::chrono::seconds(5))
            {
                // Поток зависел — detach (он завершится сам при shutdown peer)
                m_network_thread.detach();
                break;
            }
        }
    }
    
    // -----------------------------------------------------------------------
    // Шаг 4: Закрываем SLikeNet peer
    // -----------------------------------------------------------------------
    if (m_peer)
    {
        // m_peer->Shutdown(100);
        // RAKNET_NAMESPACE::RakPeerInterface::DestroyInstance(m_peer);
        m_peer = nullptr;
    }
    
    // -----------------------------------------------------------------------
    // Шаг 5: Очищаем очередь и состояние
    // -----------------------------------------------------------------------
    m_packet_queue->clear();
    SetState(ConnectionState::Disconnected);
    
    if (m_event_callback)
    {
        m_event_callback(NetworkEvent::Disconnected, "Disconnected from server");
    }
}

// ============================================================================
void NexusNet::destroy()
{
    if (!m_initialized)
    {
        return;
    }
    
    disconnect(false);
    
    m_packet_queue.reset();
    m_initialized = false;
}

// ============================================================================
// ИГРОВОЙ ЦИКЛ — КЛЮЧЕВОЙ МЕТОД
// ============================================================================
size_t NexusNet::ProcessPackets()
{
    if (!m_initialized || !m_packet_queue)
    {
        return 0;
    }
    
    size_t processed = 0;
    
    // -----------------------------------------------------------------------
    // Обрабатываем ВСЕ пакеты из очереди (не блокируем игровой цикл)
    // -----------------------------------------------------------------------
    while (auto packet = m_packet_queue->try_pop())
    {
        ++processed;
        const auto& raw = packet->raw;
        
        // -------------------------------------------------------------------
        // Распознаём тип пакета
        // -------------------------------------------------------------------
        if (raw.size < 1) continue;
        
        uint8_t packet_id = raw.data[0];
        
        // Проверяем что это RPC пакет (0x80 = RemoteProcedureCall в RakNet)
        if (packet_id == static_cast<uint8_t>(RakNetPacketID::RemoteProcedureCall))
        {
            // RPC пакет: [0x80] [RPC_ID] [data...]
            if (raw.size >= 2)
            {
                uint8_t rpc_id = raw.data[1];
                auto samp_rpc = static_cast<SampRPC>(rpc_id);
                
                // Передаём в PacketProcessor для обработки
                // PacketProcessor сам диспетчеризирует в DialogManager и другие обработчики
                m_packet_processor.Process(samp_rpc, &raw.data[2], raw.size - 2);
            }
        }
        else
        {
            // Обычный пакет (не RPC)
            // Обработка синхронизации, пинга и т.д.
            switch (static_cast<RakNetPacketID>(packet_id))
            {
            case RakNetPacketID::ConnectionRequestAccepted:
                SetState(ConnectionState::Connected);
                break;
                
            case RakNetPacketID::DisconnectionNotification:
            case RakNetPacketID::LostConnection:
            case RakNetPacketID::ConnectionLost:
                SetState(ConnectionState::Disconnected);
                break;
                
            case RakNetPacketID::ConnectedPing:
                // Отвечаем ConnectedPong
                // В реальном проекте: m_peer->SendPong(packet->systemAddress);
                break;
                
            default:
                // Неизвестный пакет — логируем
                if (m_event_callback)
                {
                    m_event_callback(
                        NetworkEvent::PacketLossSpike,
                        "Unknown packet ID: " + std::to_string(packet_id)
                    );
                }
                break;
            }
        }
    }
    
    m_packets_received.fetch_add(processed, std::memory_order_relaxed);
    return processed;
}

// ============================================================================
void NexusNet::UpdateDialogs()
{
    // ========================================================================
    // ВЫЗЫВАЕТСЯ КАЖДЫЙ КАДР из игрового цикла ПОСЛЕ ProcessPackets()
    // 
    // Проверяет:
    // 1. Таймаут ResponseAck в DialogManager
    // 2. Максимальное количество локальных попыток закрытия
    // 
    // Это НЕ блокирует игровой цикл — быстрая проверка таймаута
    // ========================================================================
    
    if (m_initialized)
    {
        m_dialog_manager.Update();
    }
}

// ============================================================================
bool NexusNet::Send(const uint8_t* data, size_t size)
{
    if (!m_peer || !is_connected())
    {
        return false;
    }
    
    // В реальном проекте:
    // return m_peer->Send(
    //     reinterpret_cast<const char*>(data),
    //     static_cast<uint32_t>(size),
    //     HIGH_PRIORITY,
    //     0,
    //     m_server_guid,
    //     false
    // );
    
    m_packets_sent.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// ============================================================================
bool NexusNet::SendRPC(SampRPC rpc_id, const uint8_t* data, size_t size)
{
    if (!m_peer || !is_connected())
    {
        return false;
    }
    
    // Формируем RPC пакет: [0x80] [RPC_ID] [data...]
    std::vector<uint8_t> rpc_packet(1 + 1 + size);
    rpc_packet[0] = static_cast<uint8_t>(RakNetPacketID::RemoteProcedureCall);
    rpc_packet[1] = static_cast<uint8_t>(rpc_id);
    std::memcpy(&rpc_packet[2], data, size);
    
    return Send(rpc_packet.data(), rpc_packet.size());
}

// ============================================================================
bool NexusNet::is_connected() const noexcept
{
    ConnectionState state = m_state.load(std::memory_order_acquire);
    return state != ConnectionState::Idle && 
           state != ConnectionState::Disconnected &&
           state != ConnectionState::Disconnecting;
}

// ============================================================================
bool NexusNet::is_initialized() const noexcept
{
    return m_state.load(std::memory_order_acquire) == ConnectionState::Initialized;
}

// ============================================================================
uint32_t NexusNet::ping() const noexcept
{
    if (!m_peer) return 0;
    // return m_peer->GetAveragePing();
    return m_ping_ms.load(std::memory_order_relaxed);
}

// ============================================================================
float NexusNet::packet_loss_percent() const
{
    if (!m_peer) return 0.0f;
    // return m_peer->GetPacketLoss() * 100.0f;
    
    uint64_t sent = m_packets_sent.load(std::memory_order_relaxed);
    uint64_t received = m_packets_received.load(std::memory_order_relaxed);
    
    if (sent == 0) return 0.0f;
    
    return static_cast<float>(sent - received) / static_cast<float>(sent) * 100.0f;
}

// ============================================================================
// СЕТЕВОЙ ПОТОК — ГЛАВНАЯ ФУНКЦИЯ
// ============================================================================
void NexusNet::NetworkThreadMain()
{
    // -----------------------------------------------------------------------
    // Настраиваем имя потока для отладки (Windows-specific)
    // -----------------------------------------------------------------------
    #ifdef _WIN32
    // В реальном проекте можно установить имя потока для отладчика:
    // SetThreadDescription(GetCurrentThread(), L"NexusNet_Worker");
    #endif
    
    // -----------------------------------------------------------------------
    // Главный цикл сетевого потока
    // Работает пока m_shutdown != true
    // -----------------------------------------------------------------------
    while (!m_shutdown.load(std::memory_order_acquire))
    {
        // -------------------------------------------------------------------
        // Шаг 1: Получаем пакет от SLikeNet (блокирующий вызов)
        // -------------------------------------------------------------------
        // В реальном проекте:
        // RAKNET_NAMESPACE::Packet* packet = m_peer->Receive();
        // if (!packet) {
        //     std::this_thread::sleep_for(std::chrono::milliseconds(1));
        //     continue;
        // }
        
        // Заглушка — эмулируем получение пакета
        RAKNET_NAMESPACE::Packet* packet = nullptr;
        
        // Если пакет получен — обрабатываем
        if (packet)
        {
            HandlePacket(packet);
            
            // Освобождаем память пакета (SLikeNet аллоцирует внутри)
            // m_peer->DeallocatePacket(packet);
        }
        else
        {
            // Нет пакетов — спим 1ms чтобы не нагружать CPU
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        
        // -------------------------------------------------------------------
        // Шаг 2: Периодически отправляем ConnectedPing для keep-alive
        // -------------------------------------------------------------------
        // Каждые 10 секунд отправляем ping серверу
        // Это нужно для NAT traversal и обнаружения "мёртвых" соединений
    }
    
    // -----------------------------------------------------------------------
    // Поток завершается — логируем
    // -----------------------------------------------------------------------
    if (m_event_callback)
    {
        m_event_callback(NetworkEvent::Disconnected, "Network thread stopped");
    }
}

// ============================================================================
void NexusNet::HandlePacket(RAKNET_NAMESPACE::Packet* packet)
{
    if (!packet || !packet->data || packet->length == 0)
    {
        return;
    }
    
    // -----------------------------------------------------------------------
    // Копируем данные в RawPacket (потому что SLikeNet память будет освобождена)
    // -----------------------------------------------------------------------
    RawPacket raw;
    raw.size = std::min(static_cast<size_t>(packet->length), static_cast<size_t>(MAX_PACKET_SIZE));
    std::memcpy(raw.data, packet->data, raw.size);
    raw.guid = packet->guid;
    raw.timestamp = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count()
    );
    raw.is_rpc = (raw.size >= 1 && raw.data[0] == static_cast<uint8_t>(RakNetPacketID::RemoteProcedureCall));
    
    // -----------------------------------------------------------------------
    // Определяем приоритет пакета
    // -----------------------------------------------------------------------
    PacketPriority priority = PacketPriority::Normal;
    
    if (raw.size >= 1)
    {
        switch (static_cast<RakNetPacketID>(raw.data[0]))
        {
        case RakNetPacketID::ConnectionRequestAccepted:
        case RakNetPacketID::DisconnectionNotification:
        case RakNetPacketID::LostConnection:
            priority = PacketPriority::Critical;
            break;
            
        case RakNetPacketID::RemoteProcedureCall:
            // RPC пакеты — высокий приоритет
            priority = PacketPriority::High;
            break;
            
        default:
            priority = PacketPriority::Normal;
            break;
        }
    }
    
    // -----------------------------------------------------------------------
    // Кладём пакет в очередь (переход из сетевого потока в игровой)
    // -----------------------------------------------------------------------
    bool enqueued = m_packet_queue->push(QueuedPacket(std::move(raw), priority));
    
    if (!enqueued)
    {
        // Очередь переполнена! Пакет потерян.
        // Это НЕ критично — синхронизация потеряет кадр, но игра продолжит работу.
        if (m_event_callback)
        {
            m_event_callback(
                NetworkEvent::PacketLossSpike,
                "Packet queue overflow — packet dropped"
            );
        }
    }
}

// ============================================================================
void NexusNet::HandleRPCPacket(RAKNET_NAMESPACE::Packet* packet)
{
    // Этот метод будет расширен в Stage 2 для Dialog Handshake
    // Сейчас просто логируем
}

// ============================================================================
void NexusNet::HandleServerInit(RAKNET_NAMESPACE::Packet* packet)
{
    // =========================================================================
    // КЛЮЧЕВОЙ МЕТОД ДЛЯ STAGE 2 (Dialog Handshake)
    // =========================================================================
    //
    // В Stage 2 эта логика перенесена в PacketProcessor → DialogManager:
    // 1. PacketProcessor парсит ServerInit RPC
    // 2. Вызывается set_server_init_handler callback
    // 3. NexusNet меняет состояние HandshakePending → Initialized
    // 4. DialogManager готов принимать диалоги
    //
    // Этот метод оставлен для обратной совместимости и ручной обработки
    // (если ServerInit пришёл не через стандартный RPC поток)
    
    if (m_state.load(std::memory_order_acquire) == ConnectionState::HandshakePending)
    {
        SetState(ConnectionState::Initialized);
    }
}

// ============================================================================
void NexusNet::SetState(ConnectionState new_state)
{
    ConnectionState old_state = m_state.load(std::memory_order_acquire);
    
    // Не обновляем если состояние не изменилось
    if (old_state == new_state)
    {
        return;
    }
    
    m_state.store(new_state, std::memory_order_release);
    
    // Вызываем callback
    if (m_conn_callback)
    {
        m_conn_callback(old_state, new_state);
    }
}

// ============================================================================
bool NexusNet::InternalSend(const uint8_t* data, size_t size)
{
    return Send(data, size);
}
