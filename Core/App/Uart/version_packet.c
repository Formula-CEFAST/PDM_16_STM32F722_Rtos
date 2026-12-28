/* Bytes da identificacao do firmware. Sem HAL, para testar no PC. */

#include "version_packet.h"
#include <string.h>

/* "Dec 28 2026" vira "2026-12-28". O dia de um digito vem com espaco: "Dec  8 2026". */
static void IsoDate(const char *date, char output[VERSION_DATE_SIZE])
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    uint32_t month = 0u;

    while (month < 12u && memcmp(&months[month * 3u], date, 3u) != 0)
        ++month;
    ++month;
    memcpy(output, &date[7], 4u);
    output[4] = '-';
    output[5] = (char)('0' + month / 10u);
    output[6] = (char)('0' + month % 10u);
    output[7] = '-';
    output[8] = (date[4] == ' ') ? '0' : date[4];
    output[9] = date[5];
}

void Version_Encode(const Version_Info *info, uint8_t output[VERSION_PACKET_SIZE])
{
    char date[VERSION_DATE_SIZE];

    if (info->date[4] == '-')
        memcpy(date, info->date, sizeof(date));
    else
        IsoDate(info->date, date);

    memset(output, 0, VERSION_PACKET_SIZE);
    output[0] = VERSION_PACKET_FORMAT;
    output[1] = info->major;
    output[2] = info->minor;
    output[3] = info->patch;
    output[4] = info->flags;
    memcpy(&output[5], date, sizeof(date));
    for (uint32_t i = 0u; i < VERSION_COMMIT_SIZE && info->commit[i] != '\0'; ++i)
        output[5u + VERSION_DATE_SIZE + i] = (uint8_t)info->commit[i];
}
