/* Bytes das mensagens 102 e 103 e a conta que a Megasquirt faz com eles. Rodado pelo test_output_logic.py. */

#include "Can/pdm_messages.h"
#include "Saidas/overcurrent.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* MS3, "CAN Receiving": resultado = ((valor * multiply) / divide) + add */
static double Ms3(const uint8_t data[8], int offset, int size, double multiply, double divide, double add)
{
    const double raw = (size == 1) ? data[offset] : data[offset] * 256.0 + data[offset + 1];
    return raw * multiply / divide + add;
}

int main(void)
{
    uint8_t data[8];

    const Pdm_Status example = { 7u, 0x5Au, { OVERCURRENT_NORMAL, OVERCURRENT_CUT, OVERCURRENT_WARNING,
                                 OVERCURRENT_BLOCKED }, 0u, 0x05u, 1u, 2u };
    PdmMessages_Status(&example, data);
    assert(memcmp(data, (const uint8_t[]){ 7u, 3u, 0x5Au, 0xA4u, 0u, 0x05u, 1u, 2u }, 8u) == 0);

    /* Todas as combinacoes de estado das saidas, tarefas e curto: cada bit no lugar, e o pior no byte 1. */
    static const uint8_t severity[] = { 0u, 0u, 1u, 2u, 3u };     /* normal, contando, aviso, cortada, bloqueada */
    for (uint32_t n = 0u; n < 5u * 5u * 5u * 5u; ++n)
        for (uint32_t other = 0u; other < 8u * 16u; ++other)
        {
            Pdm_Status s = { .counter = (uint8_t)n, .outputsOn = (uint8_t)other, .stoppedTasks = other & 7u,
                             .shortToVbat = (uint8_t)(other >> 3), .major = 1u, .minor = 1u };
            uint32_t bits = 0u, worst = (s.shortToVbat != 0u) ? 1u : 0u;
            for (uint32_t i = 0u, rest = n; i < 4u; ++i, rest /= 5u)
            {
                s.overcurrent[i] = (uint8_t)(rest % 5u);
                if (s.overcurrent[i] == OVERCURRENT_WARNING) bits |= 1u << i;
                if (s.overcurrent[i] >= OVERCURRENT_CUT) bits |= 16u << i;
                if (severity[rest % 5u] > worst) worst = severity[rest % 5u];
            }
            if (s.stoppedTasks != 0u) worst = 4u;
            PdmMessages_Status(&s, data);
            assert(data[0] == (uint8_t)n && data[1] == worst && data[2] == other && data[3] == bits &&
                   data[4] == (other & 7u) && data[5] == (other >> 3) && data[6] == 1u && data[7] == 1u);
        }

    /* Correntes: 0,1 A, byte mais alto primeiro. */
    const uint16_t deciAmps[4] = { 0x0102u, 200u, 65535u, 0u };
    PdmMessages_Currents(deciAmps, data);
    assert(memcmp(data, (const uint8_t[]){ 1u, 2u, 0u, 200u, 0xFFu, 0xFFu, 0u, 0u }, 8u) == 0);
    assert(Ms3(data, 2, 2, 1.0, 1.0, 0.0) == 200.0 && fabs(Ms3(data, 2, 2, 1.0, 10.0, 0.0) - 20.0) < 1e-9);

    assert(PdmMessages_DeciAmps(2100.0f, 100u, 0.01f) == 200u);   /* 2000 contagens a 10 mA = 20 A */
    assert(PdmMessages_DeciAmps(50.0f, 100u, 0.01f) == 0u);       /* abaixo do zero */
    assert(PdmMessages_DeciAmps(4095.0f, 0u, 0.0f) == 0u);        /* sem calibracao */
    assert(PdmMessages_DeciAmps(4095.0f, 0u, 1000.0f) == 65535u);
    assert(PdmMessages_DeciAmps(NAN, 0u, 1.0f) == 0u);
    puts("mensagens da PDM: ok");
    return 0;
}
