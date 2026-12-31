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

/* Grava como os firmwares das versoes 3 (sem a PC9) e 4: sem os pulsos dos servos, e com zero no lugar
   dos periodos. offset em bytes. */
static uint32_t SaveOld(uint32_t version, uint32_t offset, uint8_t duty)
{
    static uint8_t image[CONFIG_V4_SIZE];
    const PdmConfig config = WithDuty(duty);
    const uint8_t tail[4] = { config.servo_input, config.esc_input, 0u, 0u };
    const uint32_t size = (version == 4u) ? CONFIG_V4_SIZE : CONFIG_V3_SIZE;
    uint32_t trailer[3] = { version, 0u, 0x47464350u };

    memcpy(image, &config, size - 4u);
    memcpy(&image[size - 4u], tail, 4u);
    trailer[1] = BootCRC_Calculate(image, size);
    memcpy((uint8_t *)fakeFlash + offset, image, size);
    memcpy((uint8_t *)fakeFlash + offset + size, trailer, sizeof(trailer));
    return offset + size + sizeof(trailer);
}

static void MigrationFrom(uint32_t version, uint32_t most)
{
    PdmConfig config, expected;

    for (uint32_t count = 1u; count <= most; ++count)       /* setor com 1 ou mais gravacoes antigas */
    {
        uint32_t end = 0u;
        memset(fakeFlash, 0xFF, sizeof(fakeFlash));
        for (uint32_t i = 0u; i < count; ++i)
            end = SaveOld(version, end, (uint8_t)(10u + i));
        memset(&config, 0xEE, sizeof(config));
        assert(ConfigStore_Load(&config));
        expected = WithDuty((uint8_t)(9u + count));
        assert(memcmp(&config, &expected, sizeof(config)) == 0);      /* tudo igual, e o novo com o padrao */

        /* Queda de energia na primeira gravacao nova: sem apagar o setor, vale a antiga. */
        const int before = erases;
        config = WithDuty(50u);
        config.outputs[OUT_ON_C9].conditions[0] = config.outputs[OUT_PC8].conditions[0];
        config.servos[SERVO_2] = (Config_Servo){ 900u, 2100u };
        config.servo_period_ms = 5u;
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
    const uint32_t stride = ((version == 4u) ? CONFIG_V4_SIZE : CONFIG_V3_SIZE) + 12u;
    memset(fakeFlash, 0xFF, sizeof(fakeFlash));
    config = WithDuty(30u);
    assert(ConfigStore_Save(&config));
    SaveOld(version, 2u * stride, 31u);
    assert(LoadedDuty() == 31);
    config = WithDuty(32u);
    assert(ConfigStore_Save(&config) && LoadedDuty() == 32);
    /* Alterada: ignora. */
    memset(fakeFlash, 0xFF, sizeof(fakeFlash));
    SaveOld(version, 0u, 20u);
    fakeFlash[100] ^= 1u;
    assert(LoadedDuty() == -1);
}

static void Migration(void)
{
    _Static_assert(CONFIG_V3_SIZE == 2244u && CONFIG_V4_SIZE == 2340u, "tamanhos antigos");
    MigrationFrom(3u, 7u);
    MigrationFrom(4u, 6u);

    /* As duas no mesmo setor: a 4 foi gravada depois, na primeira posicao livre dela. */
    memset(fakeFlash, 0xFF, sizeof(fakeFlash));
    SaveOld(3u, SaveOld(3u, 0u, 20u), 21u);
    SaveOld(4u, 2u * (CONFIG_V4_SIZE + 12u), 22u);
    assert(LoadedDuty() == 22);
    SaveOld(3u, 4u * (CONFIG_V3_SIZE + 12u), 23u);          /* e depois a 3 de novo */
    assert(LoadedDuty() == 23);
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
    REJECT(CONFIG_CHECK_SERVO, c.servos[SERVO_1].pulse_0_us = 499u);
    REJECT(CONFIG_CHECK_SERVO, c.servos[SERVO_PWM5].pulse_100_us = 2501u);
    REJECT(CONFIG_CHECK_OK, c.servos[SERVO_2] = ((Config_Servo){ 2500u, 500u }));
    REJECT(CONFIG_CHECK_SERVO, c.servo_period_ms = 0u);
    REJECT(CONFIG_CHECK_SERVO, c.esc_period_ms = 3u);       /* 333 Hz cai na leitura do ADC1 */
    REJECT(CONFIG_CHECK_OK, c.servo_period_ms = 5u; c.esc_period_ms = 10u);
}

int main(void)
{
    Store();
    Migration();
    Check();
    puts("configuracao na flash: ok");
    return 0;
}
