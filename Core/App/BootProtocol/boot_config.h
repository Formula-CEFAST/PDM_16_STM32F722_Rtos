#ifndef PDM_BOOT_CONFIG_H
#define PDM_BOOT_CONFIG_H

#define BOOT_PROTOCOL_VERSION 1U
#define BOOT_CMD_GET_INFO     0x01U
#define BOOT_CMD_BEGIN_UPDATE 0x03U
#define BOOT_CMD_WRITE_CHUNK  0x04U
#define BOOT_CMD_END_UPDATE   0x05U
#define BOOT_CMD_RESET        0x06U

/* ID do alvo no protocolo. Nao e o ID de silicio do MCU. */
#define BOOT_TARGET_ID        0x0722U
#define BOOT_METADATA_ADDRESS 0x0800C000U                /* Setor 3 */
#define BOOT_APP_ADDRESS      0x08010000U                /* Setor 4 */
#define BOOT_FLASH_END        0x08080000U
#define BOOT_APP_CAPACITY     (BOOT_FLASH_END - BOOT_APP_ADDRESS)
#define BOOT_PROGRAM_UNIT     8U
#define BOOT_VECTOR_BYTES     480U
#define BOOT_APP_MIN_SIZE     (BOOT_VECTOR_BYTES + 2U)
#define BOOT_APP_RAM_END      0x20040000U
#define BOOT_WINDOW_MS        500U
#define BOOT_REQUEST_MARKER   0x32324650U                /* "PF22" */

/* 0.3.0: apaga, grava, confere e inicia a aplicacao. */
#define BOOT_VERSION_MAJOR    0U
#define BOOT_VERSION_MINOR    3U
#define BOOT_VERSION_PATCH    0U

#endif
