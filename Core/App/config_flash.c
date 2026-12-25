/*
 * config_flash.c
 *
 * O codigo roda da propria Flash, entao o processador para enquanto ela apaga ou grava.
 */

#include "config_flash.h"
#include "stm32f7xx_hal.h"

/* No firmware antigo, sem bootloader, o programa ocupa o setor 2. */
static bool SectorIsFree(void)
{
    return SCB->VTOR >= CONFIG_FLASH_BASE + CONFIG_FLASH_SIZE;
}

bool ConfigFlash_Erase(void)
{
    FLASH_EraseInitTypeDef erase = {
        .TypeErase = FLASH_TYPEERASE_SECTORS,
        .Sector = FLASH_SECTOR_2,
        .NbSectors = 1u,
        .VoltageRange = FLASH_VOLTAGE_RANGE_3,
    };
    uint32_t failedSector;

    if (!SectorIsFree() || HAL_FLASH_Unlock() != HAL_OK)
        return false;
    const bool ok = HAL_FLASHEx_Erase(&erase, &failedSector) == HAL_OK;
    (void)HAL_FLASH_Lock();
    return ok;
}

bool ConfigFlash_Program(const uint32_t *address, const uint32_t *words, uint32_t count)
{
    if (!SectorIsFree() || HAL_FLASH_Unlock() != HAL_OK)
        return false;
    bool ok = true;
    for (uint32_t i = 0u; ok && i < count; ++i)
        ok = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, (uint32_t)&address[i], words[i]) == HAL_OK;
    (void)HAL_FLASH_Lock();
    return ok;
}
