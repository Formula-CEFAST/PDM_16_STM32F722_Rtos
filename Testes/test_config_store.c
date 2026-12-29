/* Testa a gravacao da configuracao em uma Flash simulada. Rode com test_output_logic.py. */

#include "Config/config_store.h"
#include "Config/config_flash.h"
#include "BootProtocol/boot_crc.h"

#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

uint32_t fakeFlash[CONFIG_FLASH_SIZE / 4u];
static int32_t wordsLeft = INT32_MAX;       /* a energia cai quando chega a 0 */
static int erases;

bool ConfigFlash_Erase(void)
{
    if (wordsLeft <= 0)
        return false;
    memset(fakeFlash, 0xFF, sizeof(fakeFlash));
    erases++;
    return true;
}

bool ConfigFlash_Program(const uint32_t *address, const uint32_t *words, uint32_t count)
{
    uint32_t *target = &fakeFlash[address - fakeFlash];
    for (uint32_t i = 0u; i < count; ++i)
    {
        if (wordsLeft-- <= 0)
            return false;
        assert(target[i] == UINT32_MAX);    /* nunca grava por cima */
        target[i] = words[i];
    }
    return true;
}

static PdmConfig WithDuty(uint8_t duty)
{
    PdmConfig config = pdmConfig;
    config.outputs[OUT_PC8].on_duty = duty;
    return config;
}

static int LoadedDuty(void)                 /* -1: nada gravado */
{
    PdmConfig config;
    memset(&config, 0, sizeof(config));
    return ConfigStore_Load(&config) ? config.outputs[OUT_PC8].on_duty : -1;
}

static void Store(void)
{
    PdmConfig config;
    memset(fakeFlash, 0xFF, sizeof(fakeFlash));
    assert(LoadedDuty() == -1);

    for (uint8_t n = 1u; n <= 60u; ++n)
    {
        config = WithDuty(n);
        assert(ConfigStore_Save(&config) && LoadedDuty() == n);
    }
    printf("60 gravacoes, %d apagamentos\n", erases);
    assert(erases == 9);                    /* cabem 6 gravacoes no setor */

    /* Queda de energia em cada palavra de uma gravacao: vale a anterior, e a proxima funciona. */
    for (int32_t cut = 0; cut <= (int32_t)(sizeof(PdmConfig) / 4u + 2u); ++cut)
    {
        memset(fakeFlash, 0xFF, sizeof(fakeFlash));
        config = WithDuty(10u);
        assert(ConfigStore_Save(&config));
        config = WithDuty(20u);
        wordsLeft = cut;
        assert(!ConfigStore_Save(&config));
        wordsLeft = INT32_MAX;
        assert(LoadedDuty() == 10);
        config = WithDuty(30u);
        assert(ConfigStore_Save(&config) && LoadedDuty() == 30);
    }

    /* Lixo no setor, ou registro alterado: ignora, sem travar. */
    memset(fakeFlash, 0x5A, sizeof(fakeFlash));
    assert(LoadedDuty() == -1);
    config = WithDuty(40u);
    assert(ConfigStore_Save(&config) && LoadedDuty() == 40);
    fakeFlash[100] ^= 1u;
    assert(LoadedDuty() == -1);
}

/* Grava como o firmware da versao 3: registro de 2256 bytes, sem a PC9. */
static void SaveV3(uint32_t index, uint8_t duty)
{
    static uint32_t record[(CONFIG_V3_SIZE + 12u) / 4u];
    const PdmConfig config = WithDuty(duty);
    const size_t before = offsetof(PdmConfig, outputs[OUT_ON_C9]);
    const uint32_t words = CONFIG_V3_SIZE / 4u;

    memcpy(record, &config, before);
    memcpy((uint8_t *)record + before, &config.servo_input, 4u);
    record[words] = 3u;
    record[words + 1u] = BootCRC_Calculate((const uint8_t *)record, CONFIG_V3_SIZE);
    record[words + 2u] = 0x47464350u;
    memcpy(&fakeFlash[index * (words + 3u)], record, sizeof(record));
}

static void Migration(void)
{
    PdmConfig config, expected;

    _Static_assert(CONFIG_V3_SIZE == 2244u, "a versao 3 tem 2244 bytes");
    for (uint32_t count = 1u; count <= 7u; ++count)         /* setor com 1 a 7 gravacoes antigas */
    {
        memset(fakeFlash, 0xFF, sizeof(fakeFlash));
        for (uint32_t i = 0u; i < count; ++i)
            SaveV3(i, (uint8_t)(10u + i));
        memset(&config, 0xEE, sizeof(config));
        assert(ConfigStore_Load(&config));
        expected = WithDuty((uint8_t)(9u + count));
        assert(memcmp(&config, &expected, sizeof(config)) == 0);      /* tudo igual e a PC9 sempre ligada */

        /* Queda de energia na primeira gravacao nova: sem apagar o setor, vale a antiga. */
        const int before = erases;
        config = WithDuty(50u);
        config.outputs[OUT_ON_C9].conditions[0] = config.outputs[OUT_PC8].conditions[0];
        wordsLeft = 300;
        assert(!ConfigStore_Save(&config));
        wordsLeft = INT32_MAX;
        assert(LoadedDuty() == ((erases == before) ? (int)(9u + count) : -1));
        for (uint8_t n = 51u; n <= 65u; ++n)
        {
            config.outputs[OUT_PC8].on_duty = n;
            assert(ConfigStore_Save(&config) && ConfigStore_Load(&expected));
            assert(memcmp(&config, &expected, sizeof(config)) == 0);
        }
    }
    /* Voltou ao firmware antigo e gravou depois: a mais nova vale. */
    memset(fakeFlash, 0xFF, sizeof(fakeFlash));
    config = WithDuty(30u);
    assert(ConfigStore_Save(&config));
    SaveV3(2u, 31u);
    assert(LoadedDuty() == 31);
    config = WithDuty(32u);
    assert(ConfigStore_Save(&config) && LoadedDuty() == 32);
    /* Alterada: ignora. */
    memset(fakeFlash, 0xFF, sizeof(fakeFlash));
    SaveV3(0u, 20u);
    fakeFlash[100] ^= 1u;
    assert(LoadedDuty() == -1);
}

#define REJECT(code, change) do { PdmConfig c = pdmConfig; change; assert(PdmConfig_Check(&c) == (code)); } while (0)

static void Check(void)
{
    assert(PdmConfig_Check(&pdmConfig) == CONFIG_CHECK_OK);
    REJECT(CONFIG_CHECK_INPUT + 3u, c.inputs[3].id = 0x800u);
    REJECT(CONFIG_CHECK_INPUT + 11u, c.inputs[11].byte = 7u);           /* 16 bits nao cabe */
    REJECT(CONFIG_CHECK_INPUT + 6u, c.inputs[6].bit = 8u);
    REJECT(CONFIG_CHECK_INPUT, c.inputs[0].type = 6u);
    REJECT(CONFIG_CHECK_INPUT, c.inputs[0].scale = 0.0f);
    REJECT(CONFIG_CHECK_INPUT, c.inputs[0].offset = NAN);
    REJECT(CONFIG_CHECK_OUTPUT + 3u, c.outputs[3].on_duty = 101u);
    REJECT(CONFIG_CHECK_OUTPUT + 3u, c.outputs[3].duty_input = 31u);    /* entrada vazia */
    REJECT(CONFIG_CHECK_OUTPUT + 1u, c.outputs[1].conditions[0].input = 40u);
    REJECT(CONFIG_CHECK_OUTPUT + 1u, c.outputs[1].conditions[0].compare = 4u);
    REJECT(CONFIG_CHECK_OUTPUT + 4u, c.outputs[4].conditions[0].off_value = 5.0f);
    REJECT(CONFIG_CHECK_OUTPUT + 4u, c.outputs[4].duty_input = 0u);     /* rele nao tem duty */
    REJECT(CONFIG_CHECK_OUTPUT + 9u, c.outputs[OUT_ON_C11].duty_input = 0u);
    REJECT(43u, c.outputs[OUT_ON_C9].duty_input = 0u);
    REJECT(44u, c.esc_input = 30u);
    REJECT(CONFIG_CHECK_OUTPUT + 5u, c.outputs[OUT_ON_B13].conditions[3].input = 31u);
    REJECT(CONFIG_CHECK_OUTPUT, c.outputs[0].max_current = INFINITY);
    REJECT(CONFIG_CHECK_OUTPUT, c.outputs[0].amps_per_count = NAN);
    REJECT(CONFIG_CHECK_OUTPUT, c.outputs[0].amps_per_count = -1.0f);
    REJECT(CONFIG_CHECK_OUTPUT + 1u, c.outputs[1].adc_zero = 4096u);
    REJECT(CONFIG_CHECK_OUTPUT + 2u, c.outputs[2].protection = 3u);
    REJECT(CONFIG_CHECK_OUTPUT + 2u, c.outputs[2].protection = PROTECTION_PROTECT);   /* sem calibracao */
    REJECT(CONFIG_CHECK_OUTPUT + 2u, c.outputs[2].protection = PROTECTION_PROTECT;
                                     c.outputs[2].amps_per_count = 0.01f; c.outputs[2].max_current = 0.0f);
    REJECT(CONFIG_CHECK_OK, c.outputs[2].protection = PROTECTION_PROTECT; c.outputs[2].amps_per_count = 0.01f);
    REJECT(CONFIG_CHECK_OUTPUT + 4u, c.outputs[4].protection = PROTECTION_WARN);      /* rele nao tem leitura */
    REJECT(CONFIG_CHECK_SERVO, c.servo_input = 30u);
}

int main(void)
{
    Store();
    Migration();
    Check();
    puts("configuracao na flash: ok");
    return 0;
}
