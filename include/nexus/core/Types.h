#pragma once
/**
 * @file Types.h
 * @brief Общие типы данных для сетевого ядра NexusNet
 * 
 * Этот файл определяет основные структуры данных, используемые
 * при передаче пакетов между сетевым потоком и игровым потоком.
 */

#include <cstdint>
#include <memory>
#include <string>
#include <variant>

namespace nexus::net
{
    // ============================================================================
    // Константы протокола SAMP 0.3.7
    // ============================================================================
    
    /// Размер MTU для SAMP протокола (стандартное значение RakNet)
    constexpr size_t SAMP_MTU = 576;
    
    /// Максимальный размер входящего пакета
    constexpr size_t MAX_PACKET_SIZE = 4096;
    
    /// Порт по умолчанию для SAMP серверов
    constexpr uint16_t SAMP_DEFAULT_PORT = 7777;
    
    /// Магическое число заголовка SAMP пакета ("SAMP")
    constexpr uint8_t SAMP_MAGIC[4] = { 'S', 'A', 'M', 'P' };
    
    // ============================================================================
    /// <summary>
    /// Идентификаторы RPC для SAMP 0.3.7 (R1/R3)
    /// Полный список для бинарной совместимости
    /// </summary>
    enum class SampRPC : uint8_t
    {
        ServerInit              = 25,   ///< Инициализация сервера (входящий)
        ClientJoin              = 29,   ///< Запрос на подключение (исходящий)
        ClientJoinAccepted      = 30,   ///< Подтверждение подключения (входящий)
        Spawn                   = 32,   ///< Спавн игрока (исходящий)
        EnterEditObject         = 33,   ///< Вход в режим редактирования объекта
        ServerCommand           = 51,   ///< Серверная команда
        DialogResponse          = 62,   ///< Ответ на диалог (исходящий)
        DialogShow              = 63,   ///< Показать диалог (входящий) — КЛЮЧЕВОЙ для Stage 2
        ClickPlayer             = 73,   ///< Клик по игроку
        ClientMessage           = 93,   ///< Клиентское сообщение
        WorldPlayerAdd          = 32,   ///< Добавление игрока в мир
        WorldPlayerRemove       = 33,   ///< Удаление игрока из мира
        WorldVehicleAdd         = 35,   ///< Добавление транспорта
        WorldVehicleRemove      = 36,   ///< Удаление транспорта
        WorldActorAdd           = 100,  ///< Добавление актёра
        ScriptSign              = 115,  ///< Script sign
        UnoccupiedSync          = 136,  ///< Синхронизация незанятых объектов
        BulletSync              = 137,  ///< Синхронизация пуль
        AimSync                 = 138,  ///< Синхронизация прицеливания
        PassengerSync           = 140,  ///< Синхронизация пассажира
        Spectator               = 143,  ///< Режим наблюдателя
        ClientCheck             = 144,  ///< Проверка клиента
        DamageVehicle           = 146,  ///< Повреждение транспорта
        GiveDamage              = 115,  ///< Нанесение урона
        GiveDamageActor         = 148,  ///< Нанесение урона актёру
        ConsoleCommand          = 51,   ///< Консольная команда
        Chat                    = 52,   ///< Чат
        CameraTarget            = 31,   ///< Цель камеры
        SetInteriorId           = 118,  ///< Установка интерьера
        SetMapIcon              = 56,   ///< Установка иконки на карте
        RemoveMapIcon          = 71,   ///< Удаление иконки с карты
        SetTeam                 = 53,   ///< Установка команды
        SetPlayerName           = 11,   ///< Установка имени игрока
        ScoreAndPing            = 153,  ///< Очки и пинг
    };
    
    // ============================================================================
    /// <summary>
    /// Идентификаторы пакетов RakNet/SLikeNet
    /// </summary>
    enum class RakNetPacketID : uint8_t
    {
        ConnectedPing           = 0x00,
        UnconnectedPing         = 0x01,
        ConnectedPong           = 0x03,
        ConnectionRequest       = 0x05,
        ConnectionRequestAccepted = 0x10,
        ConnectionAttemptFailed = 0x12,
        NewIncomingConnection   = 0x13,
        DisconnectionNotification = 0x15,
        LostConnection          = 0x20,
        ConnectionBanned        = 0x22,
        ConnectionLost          = 0x23,
        RPCMapping              = 0x24,
        DownloadProgress        = 0x25,
        RemoteProcedureCall     = 0x80, ///< Вызов удалённой процедуры
        InternalPacket          = 0x81, ///< Внутренний пакет
        Ack                     = 0xC0, ///< Подтверждение
        Nack                    = 0xA0, ///< Отрицательное подтверждение
    };
    
    // ============================================================================
    /// <summary>
    /// Состояние сетевого подключения
    /// Используется для отслеживания фазы handshake
    /// </summary>
    enum class ConnectionState : uint8_t
    {
        Idle,                   ///< Не подключено
        Connecting,             ///< Попытка подключения
        Connected,              ///< Подключено, но не инициализировано
        HandshakePending,       ///< Ожидание ServerInit (Stage 2: Dialog Handshake)
        Initialized,            ///< Полностью инициализировано, готово к игре
        Disconnecting,          ///< Процесс отключения
        Disconnected            ///< Отключено
    };
    
    // ============================================================================
    /// <summary>
    /// Приоритет пакета для обработки
    /// Высокий приоритет = обработка в первую очередь
    /// </summary>
    enum class PacketPriority : uint8_t
    {
        Low     = 0,            ///< Фоновые данные (синхронизация позиций)
        Normal  = 1,            ///< Стандартные данные (чат, команды)
        High    = 2,            ///< Важные данные (RPC, диалоги)
        Critical = 3            ///< Критичные данные (handshake, отключение)
    };
    
    // ============================================================================
    /// <summary>
    /// Сырой сетевой пакет
    /// Содержит данные непосредственно из сетевого стека
    /// </summary>
    struct RawPacket
    {
        uint8_t  data[MAX_PACKET_SIZE]; ///< Буфер данных пакета
        size_t   size = 0;              ///< Размер данных в байтах
        uint64_t guid = 0;              ///< GUID отправителя (SLikeNet)
        uint32_t timestamp = 0;         ///< Метка времени получения (для статистики)
        bool     is_rpc = false;        ///< true = RPC пакет, false = обычный пакет
        
        /// Получить указатель на данные с смещением
        [[nodiscard]] const uint8_t* data_at(size_t offset) const noexcept
        {
            return (offset < size) ? &data[offset] : nullptr;
        }
        
        /// Проверить, что пакет достаточно большой для чтения
        [[nodiscard]] bool has_size(size_t required) const noexcept
        {
            return size >= required;
        }
    };
    
    // ============================================================================
    /// <summary>
    /// Обёртка для пакетов с приоритетом
    /// Используется в потокобезопасной очереди
    /// </summary>
    struct QueuedPacket
    {
        RawPacket       raw;            ///< Сырые данные пакета
        PacketPriority  priority;       ///< Приоритет обработки
        
        /// Конструктор по умолчанию
        QueuedPacket() = default;
        
        /// Конструктор из RawPacket
        explicit QueuedPacket(RawPacket packet, PacketPriority prio = PacketPriority::Normal)
            : raw(std::move(packet)), priority(prio) {}
    };
    
    // ============================================================================
    /// <summary>
    /// Информация о сервере для подключения
    /// </summary>
    struct ServerInfo
    {
        std::string address;    ///< IP адрес (IPv4)
        uint16_t    port;       ///< Порт сервера
        std::string password;   ///< Пароль сервера (пустой = без пароля)
        std::string nickname;   ///< Никнейм игрока
        uint32_t    version;    ///< Версия клиента (0x037R5 для 0.3.7 R5)
        
        /// Получить строку адреса "IP:PORT"
        [[nodiscard]] std::string address_string() const
        {
            return address + ":" + std::to_string(port);
        }
    };
    
    // ============================================================================
    /// <summary>
    /// Событие сетевого состояния (для уведомления UI)
    /// </summary>
    enum class NetworkEvent : uint8_t
    {
        Connected,              ///< Успешное подключение
        Disconnected,           ///< Отключение
        ConnectionFailed,       ///< Ошибка подключения
        HandshakeComplete,      ///< Handshake завершён (Stage 2)
        DialogReceived,         ///< Получен диалог (Stage 2)
        PacketLossSpike,        ///< Обнаружена потеря пакетов
        HighLatency             ///< Высокая задержка (>500ms)
    };
    
} // namespace nexus::net
