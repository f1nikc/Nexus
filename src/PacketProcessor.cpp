/**
 * @file PacketProcessor.cpp
 * @brief Реализация обработчика пакетов
 * 
 * Содержит логику парсинга RPC пакетов SAMP 0.3.7
 * Все форматы основаны на реверс-инжиниринге SAMP клиентского протокола
 */

#include "nexus/core/PacketProcessor.h"
#include "nexus/core/DialogTypes.h"
#include <cstring>
#include <sstream>

using namespace nexus::net;

// ============================================================================
PacketProcessor::PacketProcessor() = default;

// ============================================================================
bool PacketProcessor::Process(SampRPC rpc_id, const uint8_t* data, size_t size)
{
    if (!data || size == 0)
    {
        ++m_errors;
        return false;
    }
    
    ++m_processed;
    
    // -----------------------------------------------------------------------
    // Всегда вызываем raw handler (для логов/отладки)
    // -----------------------------------------------------------------------
    if (m_on_raw_rpc)
    {
        m_on_raw_rpc(rpc_id, data, size);
    }
    
    // -----------------------------------------------------------------------
    // Диспетчеризация по типу RPC
    // -----------------------------------------------------------------------
    switch (rpc_id)
    {
    // ========================================================================
    case SampRPC::ServerInit:
    {
        auto init_data = ParseServerInit(data, size);
        if (init_data && m_on_server_init)
        {
            m_on_server_init(*init_data);
            return true;
        }
        break;
    }
    
    // ========================================================================
    case SampRPC::DialogShow:
    {
        auto dialog_data = ParseDialog(data, size);
        if (dialog_data && m_on_dialog)
        {
            m_on_dialog(*dialog_data);
            return true;
        }
        break;
    }
    
    // ========================================================================
    case SampRPC::ClientMessage:
    {
        auto msg_data = ParseClientMessage(data, size);
        if (msg_data && m_on_message)
        {
            m_on_message(*msg_data);
            return true;
        }
        break;
    }
    
    // ========================================================================
    default:
        // Неизвестный RPC — обрабатывается только raw handler
        return false;
    }
    
    ++m_errors;
    return false;
}

// ============================================================================
// ПАРСИНГ RPC ПАКЕТОВ
// Форматы основаны на реверс-инжиниринге SAMP 0.3.7
// ============================================================================

std::optional<ServerInitData> PacketProcessor::ParseServerInit(const uint8_t* data, size_t size)
{
    // -----------------------------------------------------------------------
    // Формат ServerInit RPC (ID: 25):
    // [PlayerID: uint32] [ShowNameTags: bool] [ShowPlayerMarkers: bool]
    // [PlayerMarkShowMode: uint8] [WorldTime: float]
    // [Position: vec3] [Angle: float] [ClassID/SpawnInfo: variable]
    // -----------------------------------------------------------------------
    
    constexpr size_t MIN_SIZE = 4 + 1 + 1 + 1 + 4 + 12 + 4; // минимум ~27 байт
    
    if (size < MIN_SIZE)
    {
        return std::nullopt; // Пакет слишком маленький
    }
    
    ServerInitData init;
    size_t offset = 0;
    
    // PlayerID (4 bytes, little-endian)
    if (size < offset + 4) return std::nullopt;
    std::memcpy(&init.player_id, &data[offset], 4);
    offset += 4;
    
    // ShowNameTags (1 byte)
    offset += 1;
    
    // ShowPlayerMarkers (1 byte)
    offset += 1;
    
    // PlayerMarkShowMode (1 byte)
    offset += 1;
    
    // WorldTime (4 bytes float)
    offset += 4;
    
    // Position (12 bytes: float x, y, z)
    if (size < offset + 12) return std::nullopt;
    std::memcpy(&init.position[0], &data[offset], 4);
    std::memcpy(&init.position[1], &data[offset + 4], 4);
    std::memcpy(&init.position[2], &data[offset + 8], 4);
    offset += 12;
    
    // Angle (4 bytes float)
    if (size < offset + 4) return std::nullopt;
    std::memcpy(&init.angle, &data[offset], 4);
    offset += 4;
    
    // Дальше идёт spawn info / class info — парсим опционально
    // Для Stage 1 достаточно базовых данных
    
    return init;
}

// ============================================================================
std::optional<DialogData> PacketProcessor::ParseDialog(const uint8_t* data, size_t size)
{
    // -----------------------------------------------------------------------
    // Формат DialogShow RPC (ID: 63):
    // [DialogID: uint16] [Style: uint8] [TitleLen: uint16] [Title: string]
    // [BodyLen: uint32] [Body: string] [Button1Len: uint16] [Button1: string]
    // [Button2Len: uint16] [Button2: string]
    // -----------------------------------------------------------------------
    
    if (size < 2 + 1 + 2) // DialogID + Style + TitleLen
    {
        return std::nullopt;
    }
    
    DialogData dialog;
    size_t offset = 0;
    
    // DialogID (2 bytes)
    std::memcpy(&dialog.dialog_id, &data[offset], 2);
    offset += 2;
    
    // Style (1 byte)
    dialog.style = data[offset];
    offset += 1;
    
    // Title (uint16 length + string)
    if (size < offset + 2) return std::nullopt;
    uint16_t title_len = 0;
    std::memcpy(&title_len, &data[offset], 2);
    offset += 2;
    
    if (size < offset + title_len) return std::nullopt;
    dialog.title.assign(reinterpret_cast<const char*>(&data[offset]), title_len);
    offset += title_len;
    
    // Body (uint32 length + string)
    if (size < offset + 4) return std::nullopt;
    uint32_t body_len = 0;
    std::memcpy(&body_len, &data[offset], 4);
    offset += 4;
    
    if (size < offset + body_len) return std::nullopt;
    dialog.body.assign(reinterpret_cast<const char*>(&data[offset]), body_len);
    offset += body_len;
    
    // Button1 (uint16 length + string)
    if (size < offset + 2) return std::nullopt;
    uint16_t btn1_len = 0;
    std::memcpy(&btn1_len, &data[offset], 2);
    offset += 2;
    
    if (size < offset + btn1_len) return std::nullopt;
    dialog.button1.assign(reinterpret_cast<const char*>(&data[offset]), btn1_len);
    offset += btn1_len;
    
    // Button2 (uint16 length + string) — ОПЦИОНАЛЬНО
    if (size >= offset + 2)
    {
        uint16_t btn2_len = 0;
        std::memcpy(&btn2_len, &data[offset], 2);
        offset += 2;
        
        if (size >= offset + btn2_len)
        {
            dialog.button2.assign(reinterpret_cast<const char*>(&data[offset]), btn2_len);
            offset += btn2_len;
        }
    }
    
    return dialog;
}

// ============================================================================
std::optional<ClientMessageData> PacketProcessor::ParseClientMessage(const uint8_t* data, size_t size)
{
    // -----------------------------------------------------------------------
    // Формат ClientMessage RPC (ID: 93):
    // [Color: uint32] [MessageLen: uint16] [Message: string]
    // -----------------------------------------------------------------------
    
    if (size < 4 + 2) // Color + MessageLen
    {
        return std::nullopt;
    }
    
    ClientMessageData msg;
    size_t offset = 0;
    
    // Color (4 bytes RGBA)
    std::memcpy(&msg.color, &data[offset], 4);
    offset += 4;
    
    // Message (uint16 length + string)
    uint16_t msg_len = 0;
    std::memcpy(&msg_len, &data[offset], 2);
    offset += 2;
    
    if (size < offset + msg_len) return std::nullopt;
    msg.text.assign(reinterpret_cast<const char*>(&data[offset]), msg_len);
    
    return msg;
}
