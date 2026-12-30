# Proteção de sobrecorrente

A PDM mede a corrente de quatro saídas, desliga a que passar do limite, tenta de novo e, se o defeito continuar,
bloqueia. Uma saída com problema não mexe nas outras.

| Etapa | Situação |
| --- | --- |
| 1. Lógica, testada no PC | Pronta |
| 2. Ligada às saídas do firmware | Pronta |
| 3. Ajustes na configuração e tela no Pitwall | Pronta |
| 4. Placa sem atuador, com corrente simulada | Passou na placa de bancada, com corrente simulada e com tensão nos pinos |
| 5. Cargas de verdade e ajuste dos limites | Falta. Depende da calibração dos sensores |

**O padrão de fábrica só avisa, sem desligar nada.** Cortar exige a calibração.

## 1. O que é protegido

| Saída | Atuador | Leitura | Pino do ADC |
| --- | --- | --- | --- |
| PC7 | Bomba de água | SW3 | PC4 |
| PC6 | Bomba de combustível | SW2 | PA7 |
| PB14 e PB12 | Servos | SW4 | PA6 |
| PC8 | Ventoinha | SW1 | PB0 |

A tabela está em [output_protection.c](../Core/App/Saidas/output_protection.c):

```c
static const uint8_t senseOf[PROTECTED_OUTPUTS] =
{
    [OUT_PC7]  = 2u,
    [OUT_PC6]  = 1u,
    [OUT_PB14] = 3u,
    [OUT_PC8]  = 0u,
};
```

Não cobre a corrente da PB12 (ela só desliga junto com a PB14), as AlwaysOn, o relé do alternador, nem duty
abaixo de uns 7%, curto demais para o ADC ler.

## 2. Como a corrente vira corte

```mermaid
flowchart LR
    ADC["ADC2<br/>mediana de cada<br/>período de 10 ms"] --> READ["ReadCurrents"]
    READ --> PROT["output_protection.c<br/>leitura de cada saída"]
    CFG["Configuração<br/>limite, tempos, modo"] --> PROT
    PROT --> OC["overcurrent.c<br/>decide"]
    OC --> CUT["Protect<br/>PWM = 0"]
    OC --> TEL["Telemetria<br/>e Pitwall"]
```

Tudo roda na tarefa das saídas, a cada 10 ms. O corte é o último passo antes do timer, então vale para a CAN, a
lógica e o modo de teste ([output_control.c](../Core/App/Saidas/output_control.c)):

```c
if (OutputProtection_Update(output, pwm > 0u, readable))
{
    canSoftStartActive[outputMap[i].channel] = false;      /* religa pela rampa */
    return 0u;
}
return OutputProtection_IsCut(output) ? 0u : pwm;
```

## 3. A decisão

```mermaid
stateDiagram-v2
    Normal --> Contando: acima do limite, depois da partida
    Contando --> Normal: abaixo de 90% do limite
    Contando --> Aviso: passou do tempo, no modo só avisa
    Aviso --> Normal: abaixo de 90% do limite
    Contando --> Cortada: passou do tempo
    Cortada --> Normal: espera e tenta de novo
    Contando --> Bloqueada: acabaram as tentativas
    Bloqueada --> Normal: rearme
```

Os exemplos são de [overcurrent.c](../Core/App/Saidas/overcurrent.c).

**Partida e tempo de corte.** Durante `start_ms` a corrente alta é tolerada. Depois, ela precisa ficar acima do
limite por `trip_ms`:

```c
if (oc->onMs <= config->start_ms || oc->state == OVERCURRENT_WARNING)
    return;                    /* partida, ou ja avisou */
oc->state = OVERCURRENT_COUNTING;
AddTime(&oc->overMs, input->elapsed_ms);
if (oc->overMs >= config->trip_ms)
    Trip(oc, config);
```

**Avisar, cortar ou bloquear:**

```c
if (config->mode == OVERCURRENT_WARN)
    oc->state = OVERCURRENT_WARNING;
else if (config->max_retry == OVERCURRENT_RETRY_FOREVER || oc->retries < config->max_retry)
    oc->state = OVERCURRENT_CUT;
else
    oc->state = OVERCURRENT_BLOCKED;
```

**Exemplo com o padrão da PC7** (partida 500 ms, corte 100 ms, espera 1000 ms, 3 tentativas), no modo que corta e
com um curto que não sai:

| Momento | O que acontece |
| --- | --- |
| 0 ms | O curto aparece com a saída já ligada |
| 100 ms | Corta |
| 1100 ms | Tentativa 1: liga, tolera 500 ms, conta 100 ms e corta de novo |
| Depois | Tentativas 2 e 3, iguais |
| Quarto corte, perto de 4,9 s | Bloqueia |

As tentativas só zeram depois de 10 s seguidos funcionando bem, para um curto intermitente também bloquear.

**Uma saída bloqueada volta** com o comando desligado por 1 s, com o botão Rearmar do Pitwall ou ao religar a PDM.

**Sem leitura:** se a saída estiver ligada e o ADC2 parar por 100 ms, a PDM avisa e não desliga.

## 4. Ajustes

Ficam na configuração, por saída ([pdm_config.h](../Core/App/Config/pdm_config.h)), e mudam pelo Pitwall.

| Campo | Para que serve | Padrão |
| --- | --- | --- |
| `protection` | Desligada, só avisa, ou corta | Só avisa |
| `max_current` | Limite, em ampères | 20, 6, 20 e 10 A (PC7, PC6, PB14, PC8) |
| `amps_per_count`, `adc_zero` | Calibração do sensor | 0, sem calibração |
| `start_ms` | Tolera a corrente de partida | 1500 ms com soft start, 500 ms sem |
| `trip_ms` | Tempo acima do limite até cortar | 100 ms |
| `retry_delay_ms`, `max_retry` | Espera e tentativas. 255 = para sempre | 1000 ms e 3. Bomba de combustível: 255 |

O limite em ampères vira contagens do ADC:

```c
const float counts = output->max_current / output->amps_per_count;
```

**Exemplo:** limite de 10 A, 0,00285 A por contagem e zero em 12. São 10 / 0,00285 = 3508 contagens acima do zero,
então a saída conta como acima do limite quando o ADC passa de 3520.

Sem calibração, só o ADC a partir de 4000 contagens conta como corrente alta. O modo que corta é recusado sem
`max_current` e `amps_per_count`:

```c
return output->protection != PROTECTION_PROTECT ||
       (output->max_current > 0.0f && output->amps_per_count > 0.0f);
```

Os bytes da telemetria e dos comandos estão em [Uart/README.md](../Uart/README.md).

## 5. Resultados no PC

### Regras, com `python Testes/test_output_logic.py`

`test_overcurrent.c` testa a decisão e `test_output_protection.c`, a leitura e os ajustes de cada saída. Todos
passam. Um exemplo de saída do programa:

```text
logica das saidas: ok
configuracao na flash: ok
sobrecorrente: ok
protecao das saidas: ok
```

### Curvas de corrente, com `python Testes/Simulacao/simular.py`

O firmware de verdade, da CAN ao PWM, roda contra motores e um ADC simulados. **Os valores dos motores são
inventados:** o teste confere a lógica, e não substitui a medição com carga.

![Curvas simuladas de partida, travamento, sobrecarga e curto](img/sobrecorrente-simulacao.png)

| Cenário | Resultado |
| --- | --- |
| Ventoinha com soft start | Corrente alta por 760 ms, sem corte com partida de 1500 ms |
| A mesma, com partida de 500 ms | **Cortou uma ventoinha boa.** Por isso o padrão é 1500 ms com soft start |
| Ventoinha que trava | 4 cortes e bloqueia |
| Bomba de combustível que trava e volta | 2 cortes, depois volta a funcionar |
| Curto na bomba de água | Bloqueia, e as outras três continuam ligadas |
| Curtos de 30 ms | Não cortam, só aparecem no histórico |
| Carga subindo aos poucos, limite de 10 A | Corta com 10,0 A |
| Ruído de 10% e até 30% de leituras falsas | Não corta a 85% do limite, corta a 115% |
| Curto com a saída ligada, 80 instantes diferentes | O pino desliga em 105 a 124 ms |
| ADC de 0 a 4095, duty de 7% a 100%, 3430 casos | Só corta acima do limite |

## 6. Teste na placa, sem atuador

Um firmware de teste troca a corrente lida pela que o PC mandar. O instante e a validade da leitura continuam
vindo do ADC2, então só o valor é simulado ([current_sim.c](../Core/App/Uart/current_sim.c)):

```c
for (uint32_t i = 0u; i < SENSES; ++i)
{
    if (simulated[i] != REAL_READING)
        value[i] = simulated[i];
}
```

⚠️ **Nunca use esse firmware no carro.** O comando `0x17` só existe quando ele é compilado com
`PDM_CORRENTE_SIMULADA`. No firmware normal esse código não entra. Sem o comando repetido por 1 s, a leitura
volta a ser a de verdade.

### Como rodar

1. No Pitwall, use **Salvar versão** e depois **Desconectar**, para soltar a porta serial.
2. Desligue os 12 V e solte os atuadores. As saídas PC7, PC6, PB14, PB12 e PC8 vão ligar.
3. Compile o firmware de teste, grave e rode, trocando `COM4` pela sua porta:

```powershell
cmake --preset Debug -B build/Teste -DPDM_CORRENTE_SIMULADA=ON
cmake --build build/Teste
python Bootloader/Host/pdm_update.py COM4 update build/Teste/PDM_16_F72_Rtos.bin
python Testes/Placa/test_sobrecorrente.py COM4
```

4. Grave de volta o firmware normal, `build/Debug/PDM_16_F72_Rtos.bin`.

No CubeIDE, no lugar do `cmake`, adicione o símbolo `PDM_CORRENTE_SIMULADA` ao compilador.

O teste leva cerca de 1 min 20 s. Ele grava uma configuração de teste, com limite de 2000 contagens, e no fim devolve
a original. O resultado sai em `build/placa/`. Se o cabo soltar no meio, a placa fica com a de teste. Para
devolver a original:

```powershell
python Testes/Placa/test_sobrecorrente.py COM4 --restaurar build/placa/configuracao_original.bin
```

### O que ele confere

| Teste | O que deve acontecer |
| --- | --- |
| Corrente alta em uma saída por vez, a 50%, 100% e 10% | Só ela corta, em 100 a 120 ms, e religa quando a corrente baixa |
| Corrente alta sem parar | 3 tentativas e bloqueia. A PC6 tenta para sempre |
| Comando desligado por 0,4 s e por 1,3 s | Só o de 1,3 s rearma |
| Rearmar uma saída pela serial | Só ela volta |
| ADC em 0, 500, 1500, 2080, 2120, 3000 e 4095 | Corta a partir de 2120: o limite é 2100, contando o zero |
| Partida alta por 200 ms e pico de 50 ms | Não corta |
| Modo só avisa | Avisa e não desliga |

### Resultado na placa

Placa de bancada em 28/12/2026, alimentada pelo ST-Link, sem 12 V e sem atuador. Foram três rodadas, e os 26
testes da proteção passaram em todas:

| Teste | Medido |
| --- | --- |
| Corrente alta em uma saída por vez, a 50%, 100% e 10% (12 testes) | Só ela cortou, com 100 ms acima do limite, e religou |
| Corrente alta sem parar em todas | PC7, PB14 e PC8 bloquearam com 4 cortes. A PC6 seguiu tentando, com 6 |
| Comando desligado por 0,4 s | Continuaram bloqueadas |
| Comando desligado por 1,3 s | Rearmaram e ligaram |
| Rearmar só a PC7 | Só ela ligou. PB14 e PC8 seguiram bloqueadas |
| ADC em 0, 500, 1500 e 2080 | Não cortou |
| ADC em 2120, 3000 e 4095 | Cortou as quatro |
| Partida com corrente alta | 0 cortes, com 190 a 200 ms acima do limite |
| Pico curto | 0 cortes, com 60 ms acima do limite |
| Modo só avisa, por 2 s | Avisou e não desligou nada |

O 27º teste confere se a configuração original voltou. Ele passou na 1ª e na 3ª rodada. Na 2ª, a serial falhou nessa
leitura, e a conferência feita depois mostrou a configuração igual. A causa provável é a ponte da Nucleo, que
corrompe alguns quadros, mas isso não foi isolado. O programa agora insiste mais antes de desistir.

Os tempos e o desligamento vêm da telemetria da própria PDM. **Os pinos não foram medidos com osciloscópio.**

### O teste encontra erros?

Antes da placa, o programa rodou no PC, por uma serial virtual, com o código do firmware. Coloquei cinco erros de
propósito, um de cada vez, e ele achou todos:

| Erro colocado | Testes que falharam |
| --- | --- |
| Leitura da PC8 trocada com a da PC6 | 6 |
| PB12 que não desliga com a PB14 | 5 |
| 60 ms a mais para cortar | 12 |
| Rearmar uma saída rearma todas | 1 |
| Modo só avisa que corta | 1 |

Ele também se recusa a rodar com o firmware normal.

### Com tensão no pino

Este passo confere a ligação entre pino e saída, que a corrente simulada não testa. Use o firmware normal, com os
12 V desligados e um potenciômetro entre 3,3 V e GND, com 1k em série, em um pino por vez. **Nunca passe de 3,3 V.**

Ligue as quatro saídas a 50% pelo modo de teste do Pitwall e suba a tensão até perto de 3,3 V. Sem calibração, o
aviso só aparece a partir de 4000 contagens, cerca de 3,2 V.

| Tensão no pino | Só pode avisar na |
| --- | --- |
| PC4 | PC7 |
| PA7 | PC6 |
| PA6 | PB14 |
| PB0 | PC8 |

O aviso de curto ao +12 V também aparece, porque a tensão continua no pino com a saída desligada.

#### Resultado na placa

Feito em 28/12/2026, na placa de bancada, sem 12 V e sem atuador. No lugar do potenciômetro foi usado um resistor
fixo de 2k, do 3,3 V da Nucleo até o circuito de medição de uma smart switch por vez. Em cada posição, as quatro
saídas ficaram a 50% por 3 s. Nesta placa, **só o circuito da U4 (servos) está soldado**. **As quatro leituras chegam na saída certa.**

O firmware liga cada saída à sua leitura por esta tabela, em que 0 é o SW1
([output_protection.c](../Core/App/Saidas/output_protection.c)):

```c
const uint8_t sense = senseOf[output];     /* PC7 = 2, PC6 = 1, PB14 = 3, PC8 = 0 */
```

Medianas em contagens do ADC, de 0 a 4095. Em negrito, a leitura que deveria responder:

| Resistor em | SW1 (PC8) | SW2 (PC6) | SW3 (PC7) | SW4 (PB14) | Aviso em |
| --- | --- | --- | --- | --- | --- |
| U4, servos (PA6) | 876 | 1041 | 958 | **728** | Nenhuma |
| U5, bomba de combustível (PA7) | 3286 | **4095** | 3524 | 10 | PC6 |
| U2, bomba de água (PC4) | 3799 | 3257 | **4095** | 10 | PC7 |
| U1, ventoinha (PB0) | **4095** | 3268 | 4095 | 10 | PC8 e PC7 |

Na U4, quatro tentativas antes dessa não valeram, porque a ligação ainda estava sendo acertada: o SW4 deu 100, 86,
1867 (com o resistor em outro ponto) e uma leitura que oscilou de 8 a 728.

- **U4:** o SW4 foi o único parado, e mudou a cada troca de ligação. Ficou em 728, abaixo das 4000 contagens, então
  não gerou aviso com o limite de fábrica. O teste com um limite menor está logo abaixo.
- **U1:** o aviso na PC7 foi falso. O SW3 parece ter guardado a carga do teste anterior: em cerca de 35 s, sem mexer
  em nada, caiu de 4095 para 4070.
- **RSENSE da U4:** as 728 contagens **não** medem o RSENSE. O R96 ainda não estava soldado nesse dia, e só foi montado
  em 29/12. O que essa leitura mostrou está em [A U4 com o R96 montado](#a-u4-com-o-r96-montado).
- **Entrada solta engana a proteção:** SW1, SW2 e SW3 não têm o circuito soldado nesta placa. Eles subiram junto com o
  vizinho e deram curto falso ao +12 V. Sem o RSENSE, uma saída pode até avisar sobrecorrente sem corrente nenhuma.
- **Trocas com a placa ligada:** da U4 até a U2, a placa não foi desligada entre as trocas. O certo é desligar antes.

#### Por que as leituras soltas sobem

Para confirmar que o problema é a falta do circuito, o mesmo resistor de 2k foi ligado do circuito da U1 (ventoinha) ao
GND, fazendo o papel do RSENSE. Medianas em contagens, com as saídas a 50% por 3 s e sem corrente nenhuma:

| Leitura | Sem resistor no GND | 2k ao GND na U1 | Repetição |
| --- | --- | --- | --- |
| **SW1, ventoinha** | 450 | **4** | **4,5** |
| SW2, bomba de combustível | 609 | 343 | 350 |
| SW3, bomba de água | 579 | 123 | 137 |
| SW4, servos (circuito soldado) | 8 | 8 | 8 |

O SW1 foi para perto de 0, como o SW4, sem mudar o firmware. O SW2 e o SW3, ainda soltos, baixaram, mas não chegaram
a 0. **A leitura alta sem corrente vem da falta do resistor ao GND.** Por que um pino solto acompanha os outros não foi
medido: o provável é que ele fique com um resto da medida anterior, porque o mesmo ADC lê os quatro em sequência.

#### Aviso dos servos (PB14) com limite menor

Com o resistor de 2k, a U4 não chega às 4000 contagens. Por isso baixei o limite só da PB14, no modo só avisa, usando
os campos da calibração. **Os valores são só para o teste, e não uma calibração:**

| Campo da PB14 | Fábrica | Teste |
| --- | --- | --- |
| `max_current` | 20 A | 3,125 A |
| `amps_per_count` | 0 | 0,0078125 |
| `adc_zero` | 0 | 0 |
| Limite que resulta | ADC a partir de 4000 | 3,125 / 0,0078125 = 400 contagens |

As quatro saídas ficaram a 50% por cerca de 3 s em cada rodada:

| Limite | SW4 | Resultado na PB14 |
| --- | --- | --- |
| De fábrica | 728 | Não avisou |
| 400 contagens | 728 | **Avisou 1600 ms depois de ligar.** PB14 e PB12 continuaram ligadas |
| 1000 contagens | Caiu de 730 para 10 | Não valeu: o resistor perdeu o contato no meio |

Os 1600 ms são os 1500 ms de `start_ms` mais os 100 ms de `trip_ms`. A telemetria chega a cada 100 ms, então essa é a
precisão da medida. Nenhuma outra saída avisou nem cortou. No fim, a configuração original voltou, conferida byte a
byte. Falta repetir o limite de 1000 com o contato firme, para confirmar que abaixo do limite não há aviso.

### Resistores ao GND em todas as entradas

Feito em 29/12/2026, na placa de bancada, sem 12 V, sem carga e com as saídas com PWM em 0. O Diogo soldou 470 Ω entre o
pino do ADC e o GND na SW1, na SW2 e na SW3, no lugar do capacitor, que estava vazio.

Com a saída desligada, a leitura fica em `offLevel`. Com ela ligada, em `filtered`. Cada uma é a mediana das amostras do
período e depois a mediana dos últimos 3 períodos ([adc_manager.c](../Core/App/Adc/adc_manager.c)):

```c
adcSw.filtered[ch] = ADC_SW_WindowValue(SW_ON, ch);
adcSw.offLevel[ch] = ADC_SW_WindowValue(SW_OFF, ch);
```

A telemetria só manda a leitura com a saída ligada. Por isso estes valores foram lidos na memória, pelo ST-Link, com o
chip rodando. Contagens do ADC, sem nada ligado nas entradas:

| Leitura | Antes, em 4 leituras | Com 470 Ω, mediana em 12 s | Com 470 Ω, menor e maior |
| --- | --- | --- | --- |
| SW1, ventoinha | 401 a 1445 | **1** | 0 a 2 |
| SW2, bomba de combustível | 573 a 1210 | **1** | 0 a 2 |
| SW3, bomba de água | 537 a 1452 | **0** | 0 a 1 |
| SW4, servos | 6 | 6 | 5 a 8 |

Depois, 3,3 V por um resistor de 2k no pino do ADC, uma entrada por vez. A conta dá 780:

| 3,3 V em | SW1 | SW2 | SW3 | SW4 |
| --- | --- | --- | --- | --- |
| SW2 | 1 | **798** | 1 | 6 |
| SW3 | 1 | 1 | **797** | 6 |
| SW1 | **796** | 1 | 1 | 6 |

As três mediram quase o mesmo, e nenhuma mexeu com as outras. A SW1 repetida mais tarde deu 798. **O pulo de uma entrada
para a outra vinha da falta do resistor ao GND.** Falta repetir com as saídas a 50%.

**A SW2 está solta de novo:** o 470 Ω dela foi tirado para montar a U4. Ela já voltou a flutuar, de 90 a 590 contagens.

### A U4 com o R96 montado

| Peça | Ligação | Valor |
| --- | --- | --- |
| R96 | Saída de corrente da VND7004 (ADC_4) ao GND: é o RSENSE | 470 Ω, soldado em 29/12 |
| R94 | Em série, da ADC_4 ao pino do ADC (ADC_SW4) | 1k |
| C31 | Do pino do ADC ao GND | Desconhecido |

Com o mesmo resistor de 2k, que pela SW1 vale 1,94k:

| 3,3 V em | SW4 medido | Esperado só com R96 e R94 |
| --- | --- | --- |
| Nenhum lugar | 3 | 0 |
| ADC_4, antes do R94 | **553** | 798 |
| ADC_SW4, depois do R94 (contato de uns 2 s) | **1674** | 1764 |

As duas leituras são menores que o esperado: há outro caminho da ADC_4 para o GND. Descontando o R96, e com o R94 em 1k:

| Medida | Tensão na ADC_4 | Resistência desse caminho |
| --- | --- | --- |
| 28/12, ainda sem o R96: 728 contagens | 0,58 V | 420 Ω |
| 29/12, 3,3 V na ADC_4 | 0,44 V | 850 Ω |
| 29/12, 3,3 V na ADC_SW4 | 0,34 V | 1270 Ω |

**Hipótese, ainda não confirmada:** é o próprio pino da VND7004, que está sem alimentação. Um resistor teria sempre o
mesmo valor, e este caminho conduz mais quando a tensão sobe, como um diodo. Nesse caso ele deve sumir com os 12 V
ligados, e o RSENSE volta a valer 470 Ω. Dois cuidados com essa conta:

- A última linha depende muito do R94. Com ele 5% fora do valor, ela vai de 780 a 2400 Ω. Se ele for de 1,04k, as duas
  medidas de 29/12 também batem com um resistor fixo de 850 Ω. Só a de 28/12 não bate.
- A medida de 28/12 foi feita com as saídas a 50%, e o ponto exato da ligação não foi anotado.

Para confirmar, meça o R96 com o multímetro, com a placa desligada, e repita com os 12 V ligados.

### Motor com PWM nos servos (pendente)

O teste vai ligar um motor de ventoinha, de uns 500 mA, na PB14. A dúvida é o C31: se o motor segurar tensão com a saída
desligada, a VND7004 sobe o pino de corrente, e o capacitor pode não descarregar antes da leitura.

O firmware usa as amostras a partir de `ADC_SW_SETTLE_US`, 450 µs depois de ligar. A da SW4 sai aos 510 µs:

```c
if ((convStart >= ADC_SW_SETTLE_US) && (convEnd <= ccr))
    ph = SW_ON;
```

O [captura_sw4.py](../Testes/Placa/captura_sw4.py) lê essas amostras pelo ST-Link e estima o capacitor. Ele só lê: não
grava, não reinicia e não liga saída. Precisa de numpy e matplotlib, do debug fechado e do firmware da placa igual ao
`.elf` do `build/Debug`:

```powershell
python Testes/Placa/captura_sw4.py medir --segundos 20
python Testes/Placa/captura_sw4.py simular
```

**Resultado simulado, e não medido**, com 50%, 1k + 470 Ω e o motor segurando tensão. O valor final é a leitura
no fim da fase ligada:

| Capacitor | Leitura do firmware | Valor final | Capacitor estimado | Leitura boa a partir de |
| --- | --- | --- | --- | --- |
| 10 nF | 167 | 189 | Menos de 47 nF | 0,5 ms |
| 47 nF | 165 | 189 | Menos de 54 nF | 0,8 ms |
| 100 nF | 169 | 188 | 100 nF | 1,3 ms |
| 220 nF | 178 | 186 | 220 nF | 2,5 ms |
| 470 nF | **255** | 190 | 462 nF | 4,8 ms |

Até 220 nF a mediana quase não sente o capacitor. A diferença para o valor final é a corrente do motor ainda subindo.

Na placa, só a leitura foi testada, com a PB14 a 100% e sem carga: 11 contagens, sem perder nenhum período no firmware.

Cuidados no teste:

- **Use duty perto de 50%.** Em 100% o capacitor não descarrega e não dá para medir.
- **A PB12 não faz PWM:** ela fica ligada direto enquanto a PB14 tiver duty. Ligue o motor só na PB14.
- **A PB14 está em só avisa:** use uma fonte com limite de corrente ou um fusível.
- **Pode aparecer curto falso com o +12 V** se o motor segurar tensão com a saída desligada. É só aviso.
- **O sinal é pequeno.** Com K típico de 13800, 470 Ω e 3,25 V, são cerca de 43 contagens por ampere: uns 21 em 500 mA.

### Firmware 1.2.0 na placa

Em 29/12/2026 o 1.2.0 (`23cf0f1`) foi gravado na placa de bancada pelo F5 do VS Code. Ele iniciou pelo bootloader, a
telemetria funcionou, e a configuração gravada e o bootloader ficaram iguais, conferidos byte a byte. A PC9 apareceu
ligada na telemetria. O resto da PC9, como mudar as condições dela pelo Pitwall, **não foi testado na placa**.

## 7. O que falta

- [ ] Conferir na placa oficial se o RSENSE das quatro está montado. Na de bancada, falta o da
  U5 (SW2). Sem ele, não ligue o modo que corta.
- [ ] Opcional: repetir na PB14 o limite de 1000 contagens, com o resistor firme. Não pode avisar.
- [ ] Repetir as leituras sem carga com as saídas a 50%, agora com os resistores ao GND.
- [ ] Medir a SW4 com o motor em PWM e confirmar o RSENSE da U4 com os 12 V ligados.
- [ ] Calibrar: `adc_zero` e `amps_per_count` de cada saída.
- [ ] Confirmar o valor de cada RSENSE. Com 3,9k, o ADC chega ao máximo perto de 11,7 A. Com 500 Ω, perto de 91 A.
- [ ] Rever os limites de fábrica: os 6 A da PC6 foram pensados para servo, e ela é a bomba de combustível.
- [ ] Medir a partida de cada atuador no modo só avisa e só então ligar o modo que corta.
