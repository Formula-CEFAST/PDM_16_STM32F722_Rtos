#ifndef PDM_BOOT_UPDATE_H
#define PDM_BOOT_UPDATE_H

#include "boot_protocol.h"
#include <stdbool.h>

typedef enum
{
    BOOT_OK = 0,
    BOOT_INVALID_ARGUMENT = 2,
    BOOT_INVALID_VECTORS = 3,
    BOOT_FLASH_ERROR = 4,
    BOOT_NO_SESSION = 5,
    BOOT_WRONG_OFFSET = 6,
    BOOT_INCOMPLETE = 7,
    BOOT_CRC_ERROR = 8
} Boot_Status;

typedef struct
{
    uint32_t size;
    uint32_t expected_crc;
    uint32_t confirmed;
    bool active;
} Boot_Update;

typedef struct
{
    uint32_t stack;
    uint32_t reset;
} Boot_AppVectors;

size_t BootUpdate_Respond(Boot_Update *update, const Boot_FrameView *request,
                          uint8_t *output, size_t capacity);
bool BootUpdate_ValidateInstalled(Boot_AppVectors *vectors);

#endif
