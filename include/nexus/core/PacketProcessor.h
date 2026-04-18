#pragma once
/**
 * @file PacketProcessor.h
 * @brief Обработчик пакетов — расшифровка и диспетчеризация RPC
 * 
 * Этот класс отвечает за:
 * 1. Парсинг сырых RPC пакетов в структурированные данные
 * 2. Валидацию данных (проверка размеров, sanity checks)
 * 3. Диспетчеризацию в соответствующие обработчики
 * 
 * Архитектура:
 * [RawPacket] --> PacketProcessor::Process() --> [Callback с структурированными данными]
 * 
 * Stage 1: Базовая обработка RPC
 * Stage 2: Добавление Dialog Handshake state machine
 * Stage 3: Интеграция с ImGui overlay
 */

#include "Types.h"
#include "DialogTypes.h"
#include <functional>
#include <unordered_map>
#include <string>
#include <optional>

namespace nexus::net
{
    // ============================================================================
    // Структуры для распарсенных RPC данных
    // ============================================================================
    
    /// <summary>
    /// Распарсенный RPC ServerInit (ID: 25)
    /// Содержит начальную информацию о сервере и игроке
    /// </summary>
    struct ServerInitData
    {
        uint32_t    player_id = 0xFFFFFFFF;     ///< ID игрока на сервере
        uint8_t     wanted_level = 0;           ///< Уровень розыска
        uint32_t    is_interior = 0;            ///< Interior ID
        float       position[3] = {0, 0, 0};   ///< Позиция спавна (X, Y, Z)
        float       angle = 0.0f;              ///< Угол поворота
        uint32_t    vehicle_id = 0;            ///< ID транспорта (если в транспорте)
        uint32_t    vehicle_seat = 0;          ///< Сиденье в транспорте
    };
    
    /// <summary>
    /// Распарсенный RPC DialogShow (ID: 63) — КЛЮЧЕВОЙ для Stage 2
    /// </summary>
    struct DialogData
    {
        uint16_t    dialog_id = 0;            ///< ID диалога
        uint8_t     style = 0;                ///< Стиль диалога (MSGBOX, INPUT, LIST, etc.)
        std::string title;                     ///< Заголовок диалога
        std::string body;                      ///< Содержимое (может содержать \t и \n)
        std::string button1;                   ///< Текст кнопки 1
        std::string button2;                   ///< Текст кнопки 2 (опционально)
    };
    
    /// <summary>
    /// Распарсенный RPC ClientMessage (ID: 93)
    /// </summary>
    struct ClientMessageData
    {
        uint32_t    color = 0xFFFFFFFF;       ///< Цвет сообщения (RGBA)
        std::string text;                      ///< Текст сообщения
    };
    
    // ============================================================================
    /// <summary>
    /// Обработчик пакетов — диспетчеризация RPC
    /// </summary>
    class PacketProcessor
    {
    public:
        /// Callback для обработанных RPC
        using ServerInitHandler = std::function<void(const ServerInitData&)>;
        using DialogHandler     = std::function<void(const DialogData&)>;
        using MessageHandler    = std::function<void(const ClientMessageData&)>;
        using RawHandler        = std::function<void(SampRPC rpc_id, const uint8_t* data, size_t size)>;
        
        /// Конструктор
        PacketProcessor();
        
        // ========================================================================
        /// <summary>
        /// Обработать сырой RPC пакет
        /// 
        /// @param rpc_id ID RPC из пакета
        /// @param data Указатель на данные RPC (без заголовка)
        /// @param size Размер данных
        /// @return true если RPC обработан, false если неизвестный RPC
        /// </summary>
        bool Process(SampRPC rpc_id, const uint8_t* data, size_t size);
        
        // ========================================================================
        // Установка обработчиков
        // ========================================================================
        
        void set_server_init_handler(ServerInitHandler handler) { m_on_server_init = std::move(handler); }
        void set_dialog_handler(DialogHandler handler) { m_on_dialog = std::move(handler); }
        void set_message_handler(MessageHandler handler) { m_on_message = std::move(handler); }
        void set_raw_handler(RawHandler handler) { m_on_raw_rpc = std::move(handler); }
        
        // ========================================================================
        // Статистика
        // ========================================================================
        
        [[nodiscard]] uint64_t processed_count() const noexcept { return m_processed; }
        [[nodiscard]] uint64_t error_count() const noexcept { return m_errors; }
        
    private:
        // ========================================================================
        // Методы парсинга RPC пакетов
        // ========================================================================
        
        /// Распарсить ServerInit RPC
        std::optional<ServerInitData> ParseServerInit(const uint8_t* data, size_t size);
        
        /// Распарсить DialogShow RPC
        std::optional<DialogData> ParseDialog(const uint8_t* data, size_t size);
        
        /// Распарсить ClientMessage RPC
        std::optional<ClientMessageData> ParseClientMessage(const uint8_t* data, size_t size);
        
        // ========================================================================
        // Поля
        // ========================================================================
        
        ServerInitHandler m_on_server_init;
        DialogHandler     m_on_dialog;
        MessageHandler    m_on_message;
        RawHandler        m_on_raw_rpc;
        
        uint64_t m_processed = 0;
        uint64_t m_errors = 0;
    };
    
} // namespace nexus::net
