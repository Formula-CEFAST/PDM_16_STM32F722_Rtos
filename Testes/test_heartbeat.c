/* Regras da vigia. Compilado e rodado pelo test_output_logic.py. */

#include "../Core/App/Vigia/heartbeat.c"
#include <assert.h>
#include <stdio.h>

#define ALL ((1u << HEARTBEAT_TASKS) - 1u)

/* Uma volta da vigia, com 10 voltas de cada tarefa que esta viva. */
static uint8_t Lap(uint32_t alive)
{
    for (uint32_t i = 0u; i < HEARTBEAT_TASKS; ++i)
        for (uint32_t n = 0u; n < 10u && (alive & (1u << i)) != 0u; ++n)
            Heartbeat_Alive((Heartbeat_Task)i);
    return Heartbeat_Check();
}

int main(void)
{
    /* Partida: as tarefas tem 1 s para rodar a primeira vez. */
    for (uint32_t i = 1u; i < HEARTBEAT_LIMIT; ++i)
        assert(Lap(0u) == 0u);
    assert(Lap(ALL) == 0u && Heartbeat_StoppedEver() == 0u);

    /* Uma hora com tudo rodando. */
    for (uint32_t i = 0u; i < 36000u; ++i)
        assert(Lap(ALL) == 0u);

    /* Cada combinacao de tarefas paradas: avisa na volta certa, so as certas, e some ao voltar. */
    uint32_t ever = 0u;
    for (uint32_t dead = 1u; dead <= ALL; ++dead)
    {
        for (uint32_t i = 1u; i < HEARTBEAT_LIMIT; ++i)
            assert(Lap(ALL & ~dead) == 0u);
        assert(Lap(ALL & ~dead) == dead && Heartbeat_Stopped() == dead);
        for (uint32_t i = 0u; i < 1000u; ++i)
            assert(Lap(ALL & ~dead) == dead);          /* o contador nao da a volta */
        ever |= dead;
        assert(Lap(ALL) == 0u && Heartbeat_Stopped() == 0u && Heartbeat_StoppedEver() == ever);
    }

    /* Gravar a configuracao para tudo, inclusive a vigia: ela perde no maximo uma volta por gravacao. */
    for (uint32_t i = 0u; i < 100u; ++i)
        assert(Lap(0u) == 0u && Lap(ALL) == 0u);
    /* Tarefa muito lenta, uma volta a cada 0,9 s, ainda conta como viva. */
    for (uint32_t i = 0u; i < 100u; ++i)
        assert(Lap((i % 9u) == 0u ? ALL : 0u) == 0u);

    /* O contador de voltas estoura depois de 497 dias e isso nao vira alarme. */
    laps[HEARTBEAT_ADC] = UINT32_MAX - 15u;
    for (uint32_t i = 0u; i < 50u; ++i)
        assert(Lap(ALL) == 0u);
    puts("vigia: ok");
    return 0;
}
