/**
 * @file RakPeerInterface_stub.cpp
 * @brief Stub реализация SLikeNet/RakNet для компиляции без реальной библиотеки
 * 
 * Этот файл предоставляет минимальную реализацию интерфейсов SLikeNet
 * чтобы код мог компилироваться и работать в демонстрационном режиме.
 * 
 * В production заменить на реальную библиотеку SLikeNet.
 */

#include "nexus/core/NexusNet.h"
#include <cstring>
#include <random>
#include <chrono>

namespace nexus::stub
{

// ============================================================================
// Внутренняя структура для эмуляции пакета
// ============================================================================
struct StubPacket
{
    uint8_t data[4096];
    uint32_t length;
    uint64_t guid;
    uint32_t systemAddress;
};

// ============================================================================
// Singleton для эмуляции сетевого состояния
// ============================================================================
class StubNetworkState
{
public:
    static StubNetworkState& instance()
    {
        static StubNetworkState state;
        return state;
    }
    
    bool is_initialized() const { return m_initialized; }
    bool is_connected() const { return m_connected; }
    uint32_t get_ping() const { return m_ping; }
    float get_packet_loss() const { return m_packet_loss; }
    
    void set_connected(bool connected) { m_connected = connected; }
    void simulate_network_conditions()
    {
        // Эмуляция изменения пинга и потерь
        static std::mt19937 rng(42);
        std::uniform_int_distribution<uint32_t> ping_dist(20, 100);
        std::uniform_real_distribution<float> loss_dist(0.0f, 2.0f);
        
        m_ping = ping_dist(rng);
        m_packet_loss = loss_dist(rng);
    }
    
private:
    StubNetworkState() 
        : m_initialized(false)
        , m_connected(false)
        , m_ping(50)
        , m_packet_loss(0.5f)
    {}
    
    bool m_initialized;
    bool m_connected;
    uint32_t m_ping;
    float m_packet_loss;
};

// ============================================================================
// Реализация RakPeerInterface (stub)
// ============================================================================
class RakPeerInterfaceStub : public RakPeerInterface
{
public:
    RakPeerInterfaceStub()
        : m_initialized(false)
        , m_connected(false)
    {}
    
    ~RakPeerInterfaceStub() override = default;
    
    bool Initialize(uint16_t max_connections, uint32_t socket_port) override
    {
        m_max_connections = max_connections;
        m_socket_port = socket_port;
        m_initialized = true;
        StubNetworkState::instance().set_connected(false);
        return true;
    }
    
    void Startup(uint32_t max_connections, int thread_priority) override
    {
        (void)max_connections;
        (void)thread_priority;
        // В stub версии ничего не делаем
    }
    
    void Connect(const char* host, uint16_t port, const char* password, int password_length) override
    {
        (void)host;
        (void)port;
        (void)password;
        (void)password_length;
        
        // Эмулируем успешное подключение
        m_connected = true;
        StubNetworkState::instance().set_connected(true);
    }
    
    void Shutdown(uint32_t block_time_ms) override
    {
        (void)block_time_ms;
        m_connected = false;
        StubNetworkState::instance().set_connected(false);
    }
    
    Packet* Receive() override
    {
        // В stub версии пакеты не получаем - это делает NexusNet через заглушки
        return nullptr;
    }
    
    void DeallocatePacket(Packet* packet) override
    {
        if (packet)
        {
            delete[] reinterpret_cast<uint8_t*>(packet);
        }
    }
    
    bool Send(const char* data, uint32_t length, int priority, char ordering_channel, uint64_t guid, bool broadcast) override
    {
        (void)data;
        (void)length;
        (void)priority;
        (void)ordering_channel;
        (void)guid;
        (void)broadcast;
        
        // В stub версии просто считаем что отправили
        return true;
    }
    
    uint32_t GetAveragePing() override
    {
        StubNetworkState::instance().simulate_network_conditions();
        return StubNetworkState::instance().get_ping();
    }
    
    float GetPacketLoss() override
    {
        return StubNetworkState::instance().get_packet_loss();
    }
    
private:
    bool m_initialized;
    bool m_connected;
    uint16_t m_max_connections;
    uint32_t m_socket_port;
};

// ============================================================================
// Фабричные функции
// ============================================================================
RakPeerInterface* RakPeerInterface::GetInstance()
{
    static RakPeerInterfaceStub instance;
    return &instance;
}

void RakPeerInterface::DestroyInstance(RakPeerInterface* instance)
{
    (void)instance;
    // В stub версии не уничтожаем singleton
}

} // namespace nexus::stub
