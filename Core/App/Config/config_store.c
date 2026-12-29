/*
 * config_store.c
 *
 * O setor guarda varios registros em sequencia, e vale o ultimo que estiver certo. Se a
 * energia cair durante uma gravacao, o anterior continua valendo. A excecao e quando o setor
 * enche e precisa ser apagado: uma queda nesse momento volta para a configuracao padrao.
 * As gravacoes da versao 3, menores, continuam valendo ate a proxima gravacao.
 */

#include "config_store.h"
#include "config_flash.h"
#include "BootProtocol/boot_crc.h"
#include <string.h>

#define RECORD_MAGIC 0x47464350u     /* "PCFG" */

typedef struct
{
    PdmConfig config;
    uint32_t  version;
    uint32_t  crc;
    uint32_t  magic;                 /* gravado por ultimo */
} Record;

#define RECORD_COUNT (CONFIG_FLASH_SIZE / sizeof(Record))

typedef struct
{
    uint8_t  config[CONFIG_V3_SIZE];
    uint32_t version;
    uint32_t crc;
    uint32_t magic;
} RecordV3;

#define RECORD_V3_COUNT (CONFIG_FLASH_SIZE / sizeof(RecordV3))

static const Record *RecordAt(uint32_t index)
{
    return (const Record *)CONFIG_FLASH_BASE + index;
}

static bool IsValid(const Record *record)
{
    return record->magic == RECORD_MAGIC && record->version == CONFIG_VERSION &&
           record->crc == BootCRC_Calculate((const uint8_t *)&record->config, sizeof(PdmConfig)) &&
           PdmConfig_Check(&record->config) == CONFIG_CHECK_OK;
}

static bool LoadV3(const RecordV3 *record, PdmConfig *config)
{
    static PdmConfig converted;

    if (record->magic != RECORD_MAGIC || record->version != 3u ||
        record->crc != BootCRC_Calculate(record->config, sizeof(record->config)))
        return false;
    PdmConfig_FromV3(record->config, &converted);
    if (PdmConfig_Check(&converted) != CONFIG_CHECK_OK)
        return false;
    *config = converted;
    return true;
}

static bool IsErased(const Record *record)
{
    const uint32_t *word = (const uint32_t *)record;
    for (uint32_t i = 0u; i < sizeof(Record) / 4u; ++i)
    {
        if (word[i] != UINT32_MAX)
            return false;
    }
    return true;
}

bool ConfigStore_Load(PdmConfig *config)
{
    const RecordV3 *const old = (const RecordV3 *)CONFIG_FLASH_BASE;
    uint32_t next = 0u;                /* fim da ultima gravacao valida da versao atual */

    for (uint32_t i = RECORD_COUNT; i-- > 0u && next == 0u; )
    {
        if (IsValid(RecordAt(i)))
        {
            *config = RecordAt(i)->config;
            next = (i + 1u) * sizeof(Record);
        }
    }
    /* A mais nova e sempre a que esta mais para o fim do setor. */
    for (uint32_t i = RECORD_V3_COUNT; i-- > 0u && i * sizeof(RecordV3) >= next; )
    {
        if (LoadV3(&old[i], config))
            return true;
    }
    return next != 0u;
}

bool ConfigStore_Save(const PdmConfig *config)
{
    static Record record;
    uint32_t index = RECORD_COUNT;

    /* Primeira posicao livre depois da ultima usada, mesmo que incompleta. */
    while (index > 0u && IsErased(RecordAt(index - 1u)))
        --index;
    if (index == RECORD_COUNT)
    {
        if (!ConfigFlash_Erase())
            return false;
        index = 0u;
    }

    record.config = *config;
    record.version = CONFIG_VERSION;
    record.crc = BootCRC_Calculate((const uint8_t *)config, sizeof(PdmConfig));
    record.magic = RECORD_MAGIC;
    return ConfigFlash_Program((const uint32_t *)RecordAt(index), (const uint32_t *)&record,
                               sizeof(Record) / 4u) &&
           memcmp(RecordAt(index), &record, sizeof(Record)) == 0;
}
