#include "boot_flash.h"
#include "stm32f7xx.h"

#define FLASH_ERRORS (FLASH_SR_OPERR | FLASH_SR_WRPERR | FLASH_SR_PGAERR | \
                      FLASH_SR_PGPERR | FLASH_SR_ERSERR | FLASH_SR_RDERR)
#define FLASH_TIMEOUT_CYCLES 80000000U /* 5 s no HSI de 16 MHz. */

/* A flash trava as leituras enquanto apaga ou grava, entao a CPU, que executa
   da propria flash, fica parada ate o fim da operacao. */

void BootFlash_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = 0xC5ACCE55U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

bool BootFlash_LayoutSupported(void)
{
    return *(const volatile uint16_t *)FLASHSIZE_BASE == 512U;
}

/* A faixa precisa caber inteira nos metadados ou na aplicacao. */
static bool InWritableArea(uint32_t address, size_t length)
{
    uint32_t end = address >= BOOT_APP_ADDRESS
                       ? BOOT_FLASH_END
                       : BOOT_METADATA_ADDRESS + g_bootSectors[0].size;
    return address >= BOOT_METADATA_ADDRESS && address < end && length <= end - address;
}

bool BootFlash_Read(uint32_t address, uint8_t *data, size_t length)
{
    if (!InWritableArea(address, length))
    {
        return false;
    }
    const volatile uint8_t *source = (const volatile uint8_t *)address;
    for (size_t i = 0U; i < length; ++i)
    {
        data[i] = source[i];
    }
    return true;
}

static bool WaitReady(void)
{
    uint32_t start = DWT->CYCCNT;
    while ((FLASH->SR & FLASH_SR_BSY) != 0U)
    {
        if (DWT->CYCCNT - start >= FLASH_TIMEOUT_CYCLES)
        {
            return false;
        }
    }
    return true;
}

static bool OpenFlash(void)
{
    if (!BootFlash_LayoutSupported() || !WaitReady())
    {
        return false;
    }
    if ((FLASH->CR & FLASH_CR_LOCK) != 0U)
    {
        FLASH->KEYR = 0x45670123U;
        FLASH->KEYR = 0xCDEF89ABU;
    }
    FLASH->SR = FLASH_ERRORS | FLASH_SR_EOP;
    return (FLASH->CR & FLASH_CR_LOCK) == 0U;
}

static bool FinishFlash(void)
{
    __DSB();
    bool ok = WaitReady() && (FLASH->SR & FLASH_ERRORS) == 0U;
    FLASH->CR = FLASH_CR_LOCK;
    return ok;
}

bool BootFlash_EraseSector(size_t index)
{
    if (index >= BOOT_SECTOR_COUNT || !OpenFlash())
    {
        return false;
    }
    const Boot_Sector *sector = &g_bootSectors[index];
    /* PSIZE = x32: exige alimentacao de 2,7 V a 3,6 V. */
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_SER | (sector->number << FLASH_CR_SNB_Pos);
    FLASH->CR |= FLASH_CR_STRT;
    if (!FinishFlash())
    {
        return false;
    }
    const volatile uint32_t *word = (const volatile uint32_t *)sector->address;
    for (uint32_t i = 0U; i < sector->size / 4U; ++i)
    {
        if (word[i] != UINT32_MAX)
        {
            return false;
        }
    }
    return true;
}

bool BootFlash_Program(uint32_t address, const uint8_t data[BOOT_PROGRAM_UNIT])
{
    if (!InWritableArea(address, BOOT_PROGRAM_UNIT) || (address % BOOT_PROGRAM_UNIT) != 0U ||
        !OpenFlash())
    {
        return false;
    }
    bool ok = true;
    for (uint32_t i = 0U; ok && i < BOOT_PROGRAM_UNIT; i += 4U)
    {
        uint32_t word = (uint32_t)data[i] | ((uint32_t)data[i + 1U] << 8) |
                        ((uint32_t)data[i + 2U] << 16) | ((uint32_t)data[i + 3U] << 24);
        volatile uint32_t *target = (volatile uint32_t *)(address + i);
        FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_PG;
        *target = word;
        __DSB();
        ok = WaitReady() && (FLASH->SR & FLASH_ERRORS) == 0U && *target == word;
    }
    return FinishFlash() && ok;
}
