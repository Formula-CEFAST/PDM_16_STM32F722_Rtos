#ifndef PDM_BOOT_FLASH_H
#define PDM_BOOT_FLASH_H

#include "boot_config.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct
{
    uint32_t address;
    uint32_t size;
    uint32_t number;
} Boot_Sector;

/* Indice 0: metadados. Demais: aplicacao, em ordem de endereco.
   Unicos setores que o bootloader pode apagar ou gravar. Os setores 0 e 1
   (bootloader) e 2 (livre) ficam fora de proposito. */
static const Boot_Sector g_bootSectors[] = {
    {BOOT_METADATA_ADDRESS, 0x4000U, 3U},
    {BOOT_APP_ADDRESS, 0x10000U, 4U},
    {0x08020000U, 0x20000U, 5U},
    {0x08040000U, 0x20000U, 6U},
    {0x08060000U, 0x20000U, 7U},
};
#define BOOT_SECTOR_COUNT (sizeof(g_bootSectors) / sizeof(g_bootSectors[0]))

bool BootFlash_LayoutSupported(void);
void BootFlash_Init(void);
bool BootFlash_EraseSector(size_t index); /* Indice em g_bootSectors. */
bool BootFlash_Program(uint32_t address, const uint8_t data[BOOT_PROGRAM_UNIT]);
bool BootFlash_Read(uint32_t address, uint8_t *data, size_t length);

#endif
