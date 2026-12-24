#include "boot_config.h"
#include "boot_protocol.h"

static void WriteU32LE(uint8_t *output, uint32_t value)
{
    for (size_t i = 0; i < 4; ++i)
    {
        output[i] = (uint8_t)value;
        value >>= 8;
    }
}

size_t BootProtocol_BuildInfoResponse(const Boot_FrameView *request,
                                     uint8_t *output, size_t output_capacity)
{
    if (request == NULL || request->command != BOOT_CMD_GET_INFO ||
        request->payload_length != 0U)
    {
        return 0U;
    }

    static const uint32_t fields[] = {
        BOOT_VERSION_MAJOR, BOOT_VERSION_MINOR, BOOT_VERSION_PATCH,
        BOOT_PROTOCOL_VERSION, BOOT_TARGET_ID, BOOT_APP_ADDRESS, BOOT_APP_CAPACITY
    };
    uint8_t payload[1 + 4 * (sizeof(fields) / sizeof(fields[0]))];
    payload[0] = 0U;
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i)
    {
        WriteU32LE(&payload[1 + 4 * i], fields[i]);
    }

    return BootProtocol_BuildFrame(BOOT_CMD_GET_INFO | BOOT_PROTOCOL_RESPONSE_FLAG,
                                   request->sequence, payload, sizeof(payload),
                                   output, output_capacity);
}
