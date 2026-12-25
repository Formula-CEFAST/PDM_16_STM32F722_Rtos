#ifndef APP_CONFIG_FLASH_H_
#define APP_CONFIG_FLASH_H_

#include <stdbool.h>
#include <stdint.h>

#define CONFIG_FLASH_SIZE 0x4000u
#ifdef CONFIG_FLASH_FAKE             /* teste no PC */
extern uint32_t fakeFlash[CONFIG_FLASH_SIZE / 4u];
#define CONFIG_FLASH_BASE fakeFlash
#else
#define CONFIG_FLASH_BASE 0x08008000u    /* setor 2: o bootloader e a atualizacao nao o usam */
#endif

bool ConfigFlash_Erase(void);
bool ConfigFlash_Program(const uint32_t *address, const uint32_t *words, uint32_t count);

#endif /* APP_CONFIG_FLASH_H_ */
