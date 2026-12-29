/* Bytes das mensagens 102, 103, 105 e 109 e a conta que a Megasquirt faz com eles. Rodado pelo test_output_logic.py. */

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

    /* 105: a Megasquirt le a temperatura como B2S. */
    PdmMessages_Board(41.26f, 3.3f, 3725999u, data);
    assert(memcmp(data, (const uint8_t[]){ 0x01u, 0x9Du, 0x0Cu, 0xE4u, 0x0Eu, 0x8Du, 0u, 0u }, 8u) == 0);
    for (int32_t t = -400; t <= 1250; ++t)          /* -40,0 a 125,0 C */
    {
        PdmMessages_Board((float)t / 10.0f, 3.0f, 0u, data);
        assert((int16_t)((data[0] << 8) | data[1]) == t && Ms3(data, 2, 2, 1.0, 1000.0, 0.0) == 3.0);
    }
    PdmMessages_Board(1e9f, -1.0f, 65535000u, data);
    assert(memcmp(data, (const uint8_t[]){ 0x7Fu, 0xFFu, 0u, 0u, 0xFFu, 0xFFu, 0u, 0u }, 8u) == 0);
    PdmMessages_Board(-1e9f, 1e9f, UINT32_MAX, data);
    assert(memcmp(data, (const uint8_t[]){ 0x80u, 0u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0u, 0u }, 8u) == 0);
    PdmMessages_Board(NAN, NAN, 999u, data);
    assert(memcmp(data, (const uint8_t[8]){ 0u }, 8u) == 0);

    /* 109: um byte por valor, cada um no seu lugar, e nunca da a volta. */
    const uint16_t alwaysOn[7] = { 1u, 20u, 254u, 255u, 256u, 65535u, 7u };
    PdmMessages_AlwaysOn(alwaysOn, data);
    assert(memcmp(data, (const uint8_t[]){ 1u, 20u, 254u, 255u, 255u, 255u, 7u, 0u }, 8u) == 0);
    assert(fabs(Ms3(data, 1, 1, 1.0, 10.0, 0.0) - 2.0) < 1e-9);
    puts("mensagens da PDM: ok");
    return 0;
}
