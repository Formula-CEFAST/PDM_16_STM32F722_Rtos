/* Bytes do comando de versao. Compilado e rodado pelo test_output_logic.py. */

#include "Uart/version_packet.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void Check(const char *date, const char *commit, uint8_t flags,
                  const char *expectedDate, const char *expectedCommit)
{
    const Version_Info info = { 1u, 2u, 3u, flags, date, commit };
    uint8_t packet[VERSION_PACKET_SIZE + 1u];
    char    field[VERSION_COMMIT_SIZE + 1u] = {0};

    packet[VERSION_PACKET_SIZE] = 0xA5u;
    Version_Encode(&info, packet);
    assert(packet[0] == VERSION_PACKET_FORMAT && packet[1] == 1u && packet[2] == 2u &&
           packet[3] == 3u && packet[4] == flags);
    assert(memcmp(&packet[5], expectedDate, VERSION_DATE_SIZE) == 0);
    memcpy(field, &packet[15], VERSION_COMMIT_SIZE);
    assert(strcmp(field, expectedCommit) == 0);
    assert(packet[VERSION_PACKET_SIZE] == 0xA5u);      /* nao escreve depois do fim */
}

int main(void)
{
    assert(VERSION_PACKET_SIZE == 27u);
    Check("2026-12-28", "607065f", VERSION_FLAG_MODIFIED, "2026-12-28", "607065f");
    Check("Dec  8 2026", "", 0u, "2026-12-08", "");                        /* CubeIDE */
    Check("Jan 31 2027", "0123456789abcdef", 3u, "2027-01-31", "0123456789ab");
    puts("versao: ok");
    return 0;
}
