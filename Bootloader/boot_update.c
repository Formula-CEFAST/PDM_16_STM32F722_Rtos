#include "boot_update.h"
#include "boot_config.h"
#include "boot_crc.h"
#include "boot_flash.h"

#define METADATA_COMMIT_MAGIC 0x344D4450U  /* bytes "PDM4" */

static uint32_t ReadU32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void WriteU32(uint8_t *p, uint32_t value)
{
    for (size_t i = 0; i < 4U; ++i)
    {
        p[i] = (uint8_t)value;
        value >>= 8U;
    }
}

static bool ValidSize(uint32_t size)
{
    return size >= BOOT_APP_MIN_SIZE && size <= BOOT_APP_CAPACITY;
}

static bool ReadVectors(uint32_t size, Boot_AppVectors *vectors)
{
    uint8_t data[8];
    if (!BootFlash_Read(BOOT_APP_ADDRESS, data, sizeof(data)))
    {
        return false;
    }
    vectors->stack = ReadU32(data);
    vectors->reset = ReadU32(data + 4);
    uint32_t reset_address = vectors->reset & ~1U;
    return (vectors->stack & 7U) == 0U && vectors->stack > 0x20000000U &&
           vectors->stack <= BOOT_APP_RAM_END && (vectors->reset & 1U) != 0U &&
           reset_address >= BOOT_APP_ADDRESS + BOOT_VECTOR_BYTES &&
           reset_address <= BOOT_APP_ADDRESS + size - 2U;
}

static bool ReadImageCrc(uint32_t size, uint32_t *crc)
{
    uint8_t chunk[128];
    uint32_t state = UINT32_MAX;
    for (uint32_t offset = 0; offset < size;)
    {
        size_t length = size - offset;
        if (length > sizeof(chunk))
        {
            length = sizeof(chunk);
        }
        if (!BootFlash_Read(BOOT_APP_ADDRESS + offset, chunk, length))
        {
            return false;
        }
        state = BootCRC_Update(state, chunk, length);
        offset += (uint32_t)length;
    }
    *crc = state ^ UINT32_MAX;
    return true;
}

bool BootUpdate_ValidateInstalled(Boot_AppVectors *vectors)
{
    uint8_t metadata[16];
    if (!BootFlash_LayoutSupported() ||
        !BootFlash_Read(BOOT_METADATA_ADDRESS, metadata, sizeof(metadata)))
    {
        return false;
    }
    uint32_t size = ReadU32(metadata);
    uint32_t expected = ReadU32(metadata + 4);
    uint32_t actual;
    return ReadU32(metadata + 8) == METADATA_COMMIT_MAGIC &&
           ReadU32(metadata + 12) == BootCRC_Calculate(metadata, 8U) &&
           ValidSize(size) && ReadVectors(size, vectors) &&
           ReadImageCrc(size, &actual) && actual == expected;
}

static Boot_Status Begin(Boot_Update *update, const Boot_FrameView *request)
{
    if (request->payload_length != 8U || !ValidSize(ReadU32(request->payload)))
    {
        return BOOT_INVALID_ARGUMENT;
    }
    update->active = false;
    update->confirmed = 0U;

    /* Metadados (indice 0) primeiro: a imagem antiga deixa de valer antes de
       ser tocada. Depois, so os setores que a imagem nova ocupa. */
    uint32_t size = ReadU32(request->payload);
    for (size_t i = 0U; i < BOOT_SECTOR_COUNT; ++i)
    {
        if (g_bootSectors[i].address < BOOT_APP_ADDRESS + size && !BootFlash_EraseSector(i))
        {
            return BOOT_FLASH_ERROR;
        }
    }
    update->size = size;
    update->expected_crc = ReadU32(request->payload + 4);
    update->active = true;
    return BOOT_OK;
}

static Boot_Status Write(Boot_Update *update, const Boot_FrameView *request)
{
    if (request->payload_length <= 4U)
    {
        return BOOT_INVALID_ARGUMENT;
    }
    if (!update->active)
    {
        return BOOT_NO_SESSION;
    }
    uint32_t offset = ReadU32(request->payload);
    if (offset != update->confirmed)
    {
        return BOOT_WRONG_OFFSET;
    }
    uint32_t length = request->payload_length - 4U;
    uint32_t remaining = update->size - offset;
    if (length > remaining || (offset % BOOT_PROGRAM_UNIT) != 0U ||
        (length < remaining && (length % BOOT_PROGRAM_UNIT) != 0U))
    {
        return BOOT_INVALID_ARGUMENT;
    }
    for (uint32_t i = 0; i < length; i += BOOT_PROGRAM_UNIT)
    {
        uint8_t word[BOOT_PROGRAM_UNIT];
        for (uint32_t j = 0; j < BOOT_PROGRAM_UNIT; ++j)
        {
            word[j] = i + j < length ? request->payload[4U + i + j] : 0xFFU;
        }
        if (!BootFlash_Program(BOOT_APP_ADDRESS + offset + i, word))
        {
            update->active = false;
            return BOOT_FLASH_ERROR;
        }
    }
    update->confirmed += length;
    return BOOT_OK;
}

static Boot_Status End(Boot_Update *update, const Boot_FrameView *request,
                       uint32_t *crc)
{
    if (request->payload_length != 0U)
    {
        return BOOT_INVALID_ARGUMENT;
    }
    if (!update->active)
    {
        return BOOT_NO_SESSION;
    }
    if (update->confirmed != update->size)
    {
        return BOOT_INCOMPLETE;
    }
    update->active = false;
    if (!ReadImageCrc(update->size, crc))
    {
        return BOOT_FLASH_ERROR;
    }
    if (*crc != update->expected_crc)
    {
        return BOOT_CRC_ERROR;
    }
    Boot_AppVectors vectors;
    if (!ReadVectors(update->size, &vectors))
    {
        return BOOT_INVALID_VECTORS;
    }
    uint8_t metadata[16];
    WriteU32(metadata, update->size);
    WriteU32(metadata + 4, *crc);
    WriteU32(metadata + 8, METADATA_COMMIT_MAGIC);
    WriteU32(metadata + 12, BootCRC_Calculate(metadata, 8U));
    if (!BootFlash_Program(BOOT_METADATA_ADDRESS, metadata) ||
        !BootFlash_Program(BOOT_METADATA_ADDRESS + BOOT_PROGRAM_UNIT, metadata + 8))
    {
        return BOOT_FLASH_ERROR;
    }
    return BOOT_OK;
}

size_t BootUpdate_Respond(Boot_Update *update, const Boot_FrameView *request,
                          uint8_t *output, size_t capacity)
{
    uint8_t payload[5];
    size_t length = 1U;
    uint32_t value = 0U;
    Boot_Status status;
    switch (request->command)
    {
        case BOOT_CMD_BEGIN_UPDATE:
            status = Begin(update, request);
            break;
        case BOOT_CMD_WRITE_CHUNK:
            status = Write(update, request);
            value = update->confirmed;
            length = 5U;
            break;
        case BOOT_CMD_END_UPDATE:
            status = End(update, request, &value);
            length = 5U;
            break;
        default:
            return 0U;
    }
    payload[0] = (uint8_t)status;
    if (length == 5U)
    {
        WriteU32(payload + 1, value);
    }
    return BootProtocol_BuildFrame(request->command | BOOT_PROTOCOL_RESPONSE_FLAG,
                                   request->sequence, payload, (uint16_t)length,
                                   output, capacity);
}
