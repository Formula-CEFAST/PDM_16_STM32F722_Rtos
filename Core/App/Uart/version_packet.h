#ifndef APP_VERSION_PACKET_H_
#define APP_VERSION_PACKET_H_

#include <stdint.h>

/* So acrescente campos no fim: o painel aceita um pacote maior. */
#define VERSION_PACKET_FORMAT 1u
#define VERSION_COMMIT_SIZE   12u
#define VERSION_DATE_SIZE     10u
#define VERSION_PACKET_SIZE   (5u + VERSION_DATE_SIZE + VERSION_COMMIT_SIZE)

#define VERSION_FLAG_MODIFIED  0x01u   /* compilado com mudancas fora do commit */
#define VERSION_FLAG_SIMULATED 0x02u   /* firmware de teste, com corrente simulada */

typedef struct
{
    uint8_t     major, minor, patch, flags;
    const char *date;                  /* "2026-12-28", ou o __DATE__ do compilador: "Dec 28 2026" */
    const char *commit;                /* "" = sem commit */
} Version_Info;

void Version_Encode(const Version_Info *info, uint8_t output[VERSION_PACKET_SIZE]);

#endif /* APP_VERSION_PACKET_H_ */
