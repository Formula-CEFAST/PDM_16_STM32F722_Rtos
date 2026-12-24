#include "boot_config.h"
#include "boot_crc.h"
#include "boot_flash.h"
#include "boot_update.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Flash simulada dos metadados ao fim da aplicacao. */
#define SIM_BASE BOOT_METADATA_ADDRESS
static uint8_t flash[BOOT_FLASH_END - SIM_BASE];
static bool programmed[sizeof(flash) / BOOT_PROGRAM_UNIT];
static size_t erased[64];
static size_t erase_count;
static size_t fail_erase = SIZE_MAX;
static uint32_t fail_program;
static uint32_t fail_read;
static bool supported_layout = true;

bool BootFlash_LayoutSupported(void)
{
    return supported_layout;
}

bool BootFlash_EraseSector(size_t index)
{
    assert(index < BOOT_SECTOR_COUNT && erase_count < sizeof(erased) / sizeof(erased[0]));
    erased[erase_count++] = index;
    if (!supported_layout || index == fail_erase)
    {
        return false;
    }
    size_t offset = g_bootSectors[index].address - SIM_BASE;
    memset(flash + offset, 0xFF, g_bootSectors[index].size);
    memset(programmed + offset / BOOT_PROGRAM_UNIT, 0,
           g_bootSectors[index].size / BOOT_PROGRAM_UNIT * sizeof(programmed[0]));
    return true;
}

bool BootFlash_Program(uint32_t address, const uint8_t data[BOOT_PROGRAM_UNIT])
{
    assert(address >= SIM_BASE && address <= BOOT_FLASH_END - BOOT_PROGRAM_UNIT);
    size_t offset = address - SIM_BASE;
    assert(offset % BOOT_PROGRAM_UNIT == 0U);
    assert(!programmed[offset / BOOT_PROGRAM_UNIT]);
    if (address == fail_program)
    {
        return false;
    }
    programmed[offset / BOOT_PROGRAM_UNIT] = true;
    memcpy(flash + offset, data, BOOT_PROGRAM_UNIT);
    return true;
}

bool BootFlash_Read(uint32_t address, uint8_t *data, size_t length)
{
    assert(address >= SIM_BASE && address < BOOT_FLASH_END);
    assert(length <= BOOT_FLASH_END - address);
    if (fail_read >= address && fail_read - address < length)
    {
        return false;
    }
    memcpy(data, flash + (address - SIM_BASE), length);
    return true;
}

static void PutU32(uint8_t *out, uint32_t word)
{
    for (size_t i = 0; i < 4; ++i)
    {
        out[i] = (uint8_t)(word >> (8U * i));
    }
}

static Boot_Status Send(Boot_Update *state, uint8_t command, const uint8_t *payload,
                        uint16_t length, uint32_t *value)
{
    Boot_FrameView request = { command, 0x1234U, length, payload };
    uint8_t reply[32];
    size_t result = BootUpdate_Respond(state, &request, reply, sizeof(reply));
    Boot_FrameView response;
    assert(BootProtocol_ParseFrame(reply, result, &response) == BOOT_FRAME_OK);
    assert(response.command == (command | BOOT_PROTOCOL_RESPONSE_FLAG));
    assert(response.sequence == request.sequence);
    assert(response.payload_length == (command == BOOT_CMD_BEGIN_UPDATE ? 1U : 5U));
    if (value != NULL)
    {
        *value = 0U;
        for (size_t i = 0; i < 4; ++i)
        {
            *value |= (uint32_t)response.payload[1U + i] << (8U * i);
        }
    }
    return (Boot_Status)response.payload[0];
}

static Boot_Status Begin(Boot_Update *state, uint32_t length, uint32_t crc)
{
    uint8_t payload[8];
    PutU32(payload, length);
    PutU32(payload + 4, crc);
    return Send(state, BOOT_CMD_BEGIN_UPDATE, payload, sizeof(payload), NULL);
}

static Boot_Status Write(Boot_Update *state, uint32_t offset, const uint8_t *data,
                        uint16_t length, uint32_t *count)
{
    uint8_t payload[256];
    assert(length <= sizeof(payload) - 4);
    PutU32(payload, offset);
    memcpy(payload + 4, data, length);
    return Send(state, BOOT_CMD_WRITE_CHUNK, payload, (uint16_t)(length + 4), count);
}

static void Transfer(Boot_Update *state, const uint8_t *data, size_t size)
{
    uint32_t confirmed;
    for (size_t offset = 0; offset < size; offset += 248U)
    {
        uint16_t length = (uint16_t)(size - offset > 248U ? 248U : size - offset);
        assert(Write(state, (uint32_t)offset, data + offset, length, &confirmed) == BOOT_OK);
        assert(confirmed == offset + length);
    }
}

/* Tabela igual a do RM0431 e apagamento so do que a imagem ocupa. */
static void TestSectors(void)
{
    static const uint32_t sizes[] = {0x4000U, 0x10000U, 0x20000U, 0x20000U, 0x20000U};
    assert(BOOT_SECTOR_COUNT == 5U && g_bootSectors[0].address == 0x0800C000U);
    for (size_t i = 0U; i < BOOT_SECTOR_COUNT; ++i)
    {
        assert(g_bootSectors[i].size == sizes[i] && g_bootSectors[i].number == i + 3U);
        uint32_t end = g_bootSectors[i].address + g_bootSectors[i].size;
        assert(end == (i + 1U < BOOT_SECTOR_COUNT ? g_bootSectors[i + 1U].address : BOOT_FLASH_END));
    }
    static const struct { uint32_t size; size_t sectors; } cases[] = {
        {BOOT_APP_MIN_SIZE, 2U}, {48164U, 2U}, {0x10000U, 2U}, {0x10001U, 3U},
        {0x30000U, 3U}, {0x30001U, 4U}, {0x50001U, 5U}, {BOOT_APP_CAPACITY, 5U},
    };
    for (size_t c = 0U; c < sizeof(cases) / sizeof(cases[0]); ++c)
    {
        Boot_Update state = {0};
        erase_count = 0U;
        assert(Begin(&state, cases[c].size, 0U) == BOOT_OK);
        assert(erase_count == cases[c].sectors);
        for (size_t i = 0U; i < erase_count; ++i)
        {
            assert(erased[i] == i);
        }
    }
    erase_count = 0U;
}

/* Imagem maxima, que atravessa todos os setores. */
static void TestFullImage(void)
{
    static uint8_t image[BOOT_APP_CAPACITY];
    for (size_t i = 0U; i < sizeof(image); ++i)
    {
        image[i] = (uint8_t)(i * 31U + (i >> 8));
    }
    PutU32(image, BOOT_APP_RAM_END);
    PutU32(image + 4, (BOOT_APP_ADDRESS + BOOT_VECTOR_BYTES) | 1U);
    uint32_t crc = BootCRC_Calculate(image, sizeof(image));
    Boot_Update state = {0};
    Boot_AppVectors vectors;
    uint32_t actual;
    assert(Begin(&state, sizeof(image), crc) == BOOT_OK);
    Transfer(&state, image, sizeof(image));
    assert(Send(&state, BOOT_CMD_END_UPDATE, NULL, 0U, &actual) == BOOT_OK && actual == crc);
    assert(memcmp(flash + (BOOT_APP_ADDRESS - SIM_BASE), image, sizeof(image)) == 0);
    assert(BootUpdate_ValidateInstalled(&vectors));
    erase_count = 0U;
}

int main(void)
{
    memset(flash, 0xFF, sizeof(flash));
    TestSectors();
    TestFullImage();
    uint8_t image[503] = {0};
    PutU32(image, BOOT_APP_RAM_END);
    PutU32(image + 4, (BOOT_APP_ADDRESS + BOOT_VECTOR_BYTES) | 1U);
    uint32_t crc = BootCRC_Calculate(image, sizeof(image));
    Boot_Update state = {0};
    Boot_AppVectors vectors;
    uint32_t actual;
    memset(flash, 0xFF, sizeof(flash));
    assert(BootCRC_Calculate((const uint8_t *)"123456789", 9) == 0xCBF43926U);
    assert(!BootUpdate_ValidateInstalled(&vectors));
    assert(Begin(&state, BOOT_APP_CAPACITY + 1U, crc) == BOOT_INVALID_ARGUMENT);
    assert(erase_count == 0U);

    assert(Begin(&state, sizeof(image), crc) == BOOT_OK);
    assert(erase_count == 2U && erased[0] == 0U && erased[1] == 1U);
    assert(Write(&state, 8U, image, 8U, &actual) == BOOT_WRONG_OFFSET && actual == 0U);
    assert(Write(&state, 0U, image, 252U, &actual) == BOOT_INVALID_ARGUMENT && actual == 0U);
    assert(Send(&state, BOOT_CMD_END_UPDATE, NULL, 0U, &actual) == BOOT_INCOMPLETE);
    Transfer(&state, image, sizeof(image));
    assert(flash[BOOT_APP_ADDRESS - SIM_BASE + sizeof(image)] == 0xFFU);
    assert(!BootUpdate_ValidateInstalled(&vectors));
    assert(Send(&state, BOOT_CMD_END_UPDATE, NULL, 0U, &actual) == BOOT_OK && actual == crc);
    assert(BootUpdate_ValidateInstalled(&vectors) && vectors.stack == BOOT_APP_RAM_END);

    fail_erase = 0U;
    assert(Begin(&state, sizeof(image), crc) == BOOT_FLASH_ERROR);
    assert(BootUpdate_ValidateInstalled(&vectors)); /* Old image was never erased. */
    fail_erase = 1U;
    assert(Begin(&state, sizeof(image), crc) == BOOT_FLASH_ERROR);
    assert(!BootUpdate_ValidateInstalled(&vectors));
    fail_erase = SIZE_MAX;

    assert(Begin(&state, sizeof(image), crc) == BOOT_OK);
    assert(Write(&state, 0U, image, 248U, &actual) == BOOT_OK);
    state = (Boot_Update){0}; /* Simulated reset during transfer. */
    assert(!BootUpdate_ValidateInstalled(&vectors));
    assert(Send(&state, BOOT_CMD_END_UPDATE, NULL, 0U, &actual) == BOOT_NO_SESSION);

    assert(Begin(&state, sizeof(image), crc) == BOOT_OK);
    fail_program = BOOT_APP_ADDRESS + 16U;
    assert(Write(&state, 0U, image, 248U, &actual) == BOOT_FLASH_ERROR && actual == 0U);
    assert(Write(&state, 0U, image, 248U, &actual) == BOOT_NO_SESSION);
    fail_program = 0;

    assert(Begin(&state, sizeof(image), crc ^ 1U) == BOOT_OK);
    Transfer(&state, image, sizeof(image));
    assert(Send(&state, BOOT_CMD_END_UPDATE, NULL, 0U, &actual) == BOOT_CRC_ERROR);
    assert(!BootUpdate_ValidateInstalled(&vectors));

    assert(Begin(&state, sizeof(image), crc) == BOOT_OK);
    Transfer(&state, image, sizeof(image));
    fail_program = BOOT_METADATA_ADDRESS + BOOT_PROGRAM_UNIT;
    assert(Send(&state, BOOT_CMD_END_UPDATE, NULL, 0U, &actual) == BOOT_FLASH_ERROR);
    assert(!BootUpdate_ValidateInstalled(&vectors));
    fail_program = 0;

    assert(Begin(&state, sizeof(image), crc) == BOOT_OK);
    Transfer(&state, image, sizeof(image));
    assert(Send(&state, BOOT_CMD_END_UPDATE, NULL, 0U, &actual) == BOOT_OK);
    fail_read = BOOT_METADATA_ADDRESS + 8U;
    assert(!BootUpdate_ValidateInstalled(&vectors));
    fail_read = BOOT_APP_ADDRESS + 128U;
    assert(!BootUpdate_ValidateInstalled(&vectors));
    fail_read = 0;
    assert(BootUpdate_ValidateInstalled(&vectors));
    flash[BOOT_APP_ADDRESS - SIM_BASE + 128U] ^= 1U;
    assert(!BootUpdate_ValidateInstalled(&vectors));
    flash[BOOT_APP_ADDRESS - SIM_BASE + 128U] ^= 1U;
    assert(BootUpdate_ValidateInstalled(&vectors));
    supported_layout = false;
    assert(!BootUpdate_ValidateInstalled(&vectors));
    assert(Begin(&state, sizeof(image), crc) == BOOT_FLASH_ERROR);
    supported_layout = true;

    PutU32(image + 4, 0x08000101U);
    assert(Begin(&state, sizeof(image), BootCRC_Calculate(image, sizeof(image))) == BOOT_OK);
    Transfer(&state, image, sizeof(image));
    assert(Send(&state, BOOT_CMD_END_UPDATE, NULL, 0U, &actual) == BOOT_INVALID_VECTORS);
    assert(!BootUpdate_ValidateInstalled(&vectors));

    puts("Passou: fluxo, limites, setores, ordem, falhas de Flash, reset parcial e recuperacao.");
    return 0;
}
