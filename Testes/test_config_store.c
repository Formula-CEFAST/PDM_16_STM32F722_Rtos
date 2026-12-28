/* Testa a gravacao da configuracao em uma Flash simulada. Rode com test_output_logic.py. */

#include "Config/config_store.h"
#include "Config/config_flash.h"

#include <assert.h>
#include <math.h>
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
    assert(erases == 8);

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
    Check();
    puts("configuracao na flash: ok");
    return 0;
}
