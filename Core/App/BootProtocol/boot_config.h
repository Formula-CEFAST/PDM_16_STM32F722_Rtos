#ifndef PDM_BOOT_CONFIG_H
#define PDM_BOOT_CONFIG_H

#define BOOT_PROTOCOL_VERSION 1U
#define BOOT_CMD_GET_INFO     0x01U

/* ID do alvo no protocolo. Nao e o ID de silicio do MCU. */
#define BOOT_TARGET_ID        0x0722U
#define BOOT_APP_ADDRESS      0x08010000U                /* Setor 4 */
#define BOOT_APP_CAPACITY     (0x08080000U - BOOT_APP_ADDRESS)

/* 0.1.0: responde somente GET_INFO, sem acesso de escrita a flash. */
#define BOOT_VERSION_MAJOR    0U
#define BOOT_VERSION_MINOR    1U
#define BOOT_VERSION_PATCH    0U

#endif
