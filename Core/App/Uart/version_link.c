/*
 * version_link.c
 *
 * Identificacao do firmware. O numero fica em version.h. O commit e a data vem do pdm_build_info.h,
 * que o CMake cria a cada compilacao. O CubeIDE nao cria esse arquivo: o commit fica vazio e a data
 * e a do compilador.
 */

#include "version_link.h"
#include "version_packet.h"
#include "uart_link.h"
#include "version.h"
#include "cmsis_os.h"

#if __has_include("pdm_build_info.h")
#include "pdm_build_info.h"
#else
#define PDM_BUILD_COMMIT   ""
#define PDM_BUILD_MODIFIED 0u
#define PDM_BUILD_DATE     __DATE__
#endif

#ifdef PDM_CORRENTE_SIMULADA
#define SIMULATED VERSION_FLAG_SIMULATED
#else
#define SIMULATED 0u
#endif

static const Version_Info info =
{
    .major = PDM_VERSION_MAJOR,
    .minor = PDM_VERSION_MINOR,
    .patch = PDM_VERSION_PATCH,
    .flags = (PDM_BUILD_MODIFIED ? VERSION_FLAG_MODIFIED : 0u) | SIMULATED,
    .date = PDM_BUILD_DATE,
    .commit = PDM_BUILD_COMMIT,
};

void VersionLink_OnRequest(const Boot_FrameView *request)
{
    uint8_t response[VERSION_PACKET_SIZE];

    Version_Encode(&info, response);
    while (UartLink_IsBusy())
        osDelay(1);
    (void)UartLink_Send(VERSION_COMMAND | BOOT_PROTOCOL_RESPONSE_FLAG, request->sequence,
                        response, sizeof(response));
}
