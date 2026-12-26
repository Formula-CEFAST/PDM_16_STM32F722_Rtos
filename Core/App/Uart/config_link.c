/*
 * config_link.c
 *
 * Le e grava a configuracao da PDM pela UART, em partes. Formato em Uart/README.md.
 */

#include "config_link.h"
#include "boot_service.h"
#include "uart_link.h"
#include "Config/config_store.h"
#include "Saidas/output_control.h"
#include "BootProtocol/boot_crc.h"
#include "FreeRTOS.h"
#include "task.h"
#include "cmsis_os.h"
#include <string.h>

#define CHUNK_SIZE       240u
#define READ_HEADER_SIZE 8u

enum { STATUS_OK = 0u, STATUS_INVALID = 2u, STATUS_FLASH = 4u, STATUS_CRC = 5u, STATUS_OUTPUT_ACTIVE = 9u };

static PdmConfig received;            /* so passa a valer no SAVE */

static uint16_t GetU16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static void Respond(const Boot_FrameView *request, const uint8_t *payload, uint16_t length)
{
    while (UartLink_IsBusy())
        osDelay(1);
    (void)UartLink_Send(request->command | BOOT_PROTOCOL_RESPONSE_FLAG, request->sequence, payload, length);
}

void ConfigLink_OnRead(const Boot_FrameView *request)
{
    static uint8_t response[READ_HEADER_SIZE + CHUNK_SIZE];
    const uint32_t offset = (request->payload_length == 2u) ? GetU16(request->payload) : UINT32_MAX;
    uint32_t length = 0u;

    response[0] = STATUS_INVALID;
    response[1] = CONFIG_VERSION;
    response[2] = (uint8_t)sizeof(PdmConfig);
    response[3] = (uint8_t)(sizeof(PdmConfig) >> 8);
    const uint32_t crc = BootCRC_Calculate((const uint8_t *)&pdmConfig, sizeof(pdmConfig));
    memcpy(&response[4], &crc, sizeof(crc));
    if (offset < sizeof(pdmConfig))
    {
        response[0] = STATUS_OK;
        length = sizeof(pdmConfig) - offset;
        if (length > CHUNK_SIZE)
            length = CHUNK_SIZE;
        memcpy(&response[READ_HEADER_SIZE], (const uint8_t *)&pdmConfig + offset, length);
    }
    Respond(request, response, (uint16_t)(READ_HEADER_SIZE + length));
}

void ConfigLink_OnWrite(const Boot_FrameView *request)
{
    uint8_t status = STATUS_INVALID;

    if (request->payload_length > 2u)
    {
        const uint32_t offset = GetU16(request->payload);
        const uint32_t length = request->payload_length - 2u;
        if (offset + length <= sizeof(received))
        {
            memcpy((uint8_t *)&received + offset, &request->payload[2], length);
            status = STATUS_OK;
        }
    }
    Respond(request, &status, sizeof(status));
}

static uint8_t Save(void)
{
    uint8_t status = STATUS_OUTPUT_ACTIVE;

    /* Com as tarefas paradas, nenhuma saida liga entre a checagem e a troca. */
    vTaskSuspendAll();
    if (!BootService_AnyOutputActive())
    {
        status = ConfigStore_Save(&received) ? STATUS_OK : STATUS_FLASH;
        if (status == STATUS_OK)
            Outputs_ApplyConfig(&received);
    }
    (void)xTaskResumeAll();
    return status;
}

/* Pedido: versao, tamanho (u16), CRC da configuracao inteira (u32). */
void ConfigLink_OnSave(const Boot_FrameView *request)
{
    uint8_t response[2] = {STATUS_INVALID, CONFIG_CHECK_OK};    /* estado, item errado */
    uint32_t crc = 0u;

    if (request->payload_length == 7u && request->payload[0] == CONFIG_VERSION &&
        GetU16(&request->payload[1]) == sizeof(PdmConfig))
    {
        memcpy(&crc, &request->payload[3], sizeof(crc));
        if (crc != BootCRC_Calculate((const uint8_t *)&received, sizeof(received)))
            response[0] = STATUS_CRC;
        else if ((response[1] = PdmConfig_Check(&received)) == CONFIG_CHECK_OK)
            response[0] = Save();
    }
    Respond(request, response, sizeof(response));
}
