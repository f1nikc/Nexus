#pragma once
/**
 * @file SLikeNetStub.h
 * @brief Stub определения для SLikeNet/RakNet интерфейсов
 * 
 * Этот файл предоставляет минимальные определения необходимые для компиляции
 * без реальной библиотеки SLikeNet. В production заменить на настоящий SLikeNet.
 */

#include <cstdint>
#include <cstddef>

// Namespace по умолчанию для stub реализации
#ifndef RAKNET_NAMESPACE
#define RAKNET_NAMESPACE nexus::stub
#endif

namespace nexus::stub
{

// ============================================================================
/// <summary>
/// Структура пакета (эмуляция SLikeNet::Packet)
/// </summary>
struct Packet
{
    uint8_t* data = nullptr;
    uint32_t length = 0;
    uint64_t guid = 0;
    uint32_t systemAddress = 0;
};

// ============================================================================
/// <summary>
/// Интерфейс RakPeerInterface (эмуляция SLikeNet)
/// </summary>
class RakPeerInterface
{
public:
    virtual ~RakPeerInterface() = default;
    
    /// Инициализировать peer
    virtual bool Initialize(uint16_t max_connections, uint32_t socket_port) = 0;
    
    /// Запустить сетевой стек
    virtual void Startup(uint32_t max_connections, int thread_priority) = 0;
    
    /// Подключиться к серверу
    virtual void Connect(const char* host, uint16_t port, const char* password, int password_length) = 0;
    
    /// Отключиться от сервера
    virtual void Shutdown(uint32_t block_time_ms) = 0;
    
    /// Получить входящий пакет (блокирующий вызов)
    virtual Packet* Receive() = 0;
    
    /// Освободить память пакета
    virtual void DeallocatePacket(Packet* packet) = 0;
    
    /// Отправить данные
    virtual bool Send(const char* data, uint32_t length, int priority, char ordering_channel, uint64_t guid, bool broadcast) = 0;
    
    /// Получить средний пинг
    virtual uint32_t GetAveragePing() = 0;
    
    /// Получить процент потерь пакетов
    virtual float GetPacketLoss() = 0;
    
    /// Получить экземпляр (singleton)
    static RakPeerInterface* GetInstance();
    
    /// Уничтожить экземпляр
    static void DestroyInstance(RakPeerInterface* instance);
};

} // namespace nexus::stub
