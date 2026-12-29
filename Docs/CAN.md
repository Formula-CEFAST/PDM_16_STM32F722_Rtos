# Mensagens CAN da PDM

O que a PDM envia, como a Megasquirt lê e como o envio foi testado. O que ela recebe está em
[ARQUITETURA.md](ARQUITETURA.md#4-do-can-até-a-saída).

**Estado em 28/12/2026:** testado no PC e na placa de bancada, em loopback. Falta a CAN do carro.

| ID (decimal) | Conteúdo | Intervalo | Enviada? |
| --- | --- | --- | --- |
| 102 | Estado da PDM e heartbeat | 100 ms | Sim |
| 103 | Corrente das quatro saídas | 100 ms | Só depois da calibração |
| 105 | Temperatura do chip, 3,3 V e tempo ligada | 1 s | Sim |
| 109 | Corrente das AlwaysOn e dos sensores | 1 s | Só depois da calibração |

IDs de 11 bits, 8 bytes, velocidade de 1 Mbit/s, a mesma do carro. Os IDs 102 a 109 estão livres nele. IDs e intervalo ficam em
[pdm_messages.h](../Core/App/Can/pdm_messages.h). Juntas ocupam cerca de 0,3% da rede.

## 102: estado da PDM

Se ela parar de chegar, a PDM travou, perdeu energia ou saiu da CAN. **Quem lê deve esperar 1 s antes de
avisar:** gravar a configuração para a PDM por até meio segundo.

| Byte | Conteúdo | Valores |
| --- | --- | --- |
| 0 | Contador | Soma 1 a cada envio |
| 1 | Estado geral, o mais grave | 0 normal, 1 aviso, 2 cortada, 3 bloqueada, 4 tarefa parada |
| 2 | Saídas ligadas no pino | bit 0 PC7, 1 PC6, 2 PB14, 3 PC8, 4 PB12, 5 PB15, 6 PC12 |
| 3 | Sobrecorrente | bits 0 a 3: aviso em PC7, PC6, PB14, PC8. Bits 4 a 7: cortada ou bloqueada |
| 4 | Tarefa parada | bit 0 saídas, 1 servos, 2 leitura de corrente |
| 5 | Curto com o +12 V | bit 0 SW1, 1 SW2, 2 SW3, 3 SW4 |
| 6, 7 | Versão | 1 e 1 na 1.1.0 |

Um curto com o +12 V também deixa o estado geral em aviso. Assim, um canal só da Megasquirt mostra qualquer
problema ([pdm_messages.c](../Core/App/Can/pdm_messages.c)):

```c
Pdm_General general = (status->shortToVbat != 0u) ? PDM_WARNING : PDM_NORMAL;
/* ... */
else if (state == OVERCURRENT_CUT || state == OVERCURRENT_BLOCKED)
{
    overcurrent |= (uint8_t)(0x10u << i);
    general = Worst(general, (state == OVERCURRENT_CUT) ? PDM_CUT : PDM_BLOCKED);
}
```

Exemplo do teste: `f3 02 0b 40 00 00 01 01` é a PB14 cortada, com PC7, PC6 e PC8 ligadas.

## 103: correntes

PC7, PC6, PB14 e PC8, 2 bytes cada, o mais alto primeiro, em 0,1 A. Exemplo: `00 64 00 96 00 be 00 33` é
10,0 A, 15,0 A, 19,0 A e 5,1 A.

Está desligada porque, sem calibração, a PDM não sabe converter para ampères. Depois de calibrar, troque para 1:

```c
#define PDM_CAN_SEND_CURRENTS  0
#define PDM_CAN_SEND_ALWAYS_ON 0
```

## 105: placa

| Byte | Conteúdo | Tipo |
| --- | --- | --- |
| 0, 1 | Temperatura do chip, em 0,1 °C | Com sinal |
| 2, 3 | Tensão de 3,3 V, em mV. Zero: ainda não leu | Sem sinal |
| 4, 5 | Tempo ligada, em segundos. Para em 65535, cerca de 18 h | Sem sinal |
| 6, 7 | Zero, reservados | |

É a temperatura **dentro do STM32**, e não a do ar nem a das smart switches. Serve para ver se a placa esquenta, não
como termômetro. A leitura muda de 1 em 1 °C. Se o tempo ligada voltar a zero com o carro andando, a PDM reiniciou.

Exemplo: `01 9d 0c e4 0e 8d 00 00` é 41,3 °C, 3,300 V e 3725 s.

## 109: AlwaysOn e sensores

Um byte por valor, em 0,1 A, até 25,5 A: PA8, PA9, PA10, PB13, PC11 e sensores. Os bytes 6 e 7 são zero.
O envio está desligado, como o da 103 (`PDM_CAN_SEND_ALWAYS_ON`). O zero e os ampères por contagem de cada AlwaysOn já
existem na configuração. Os sensores não têm esses campos, então o byte 5 sai sempre zero.

**Onde cada corrente é medida**, pelo esquemático (LowCurrentDrivers). A SW5 e a SW6 têm 4 canais e uma leitura só. SEL0
(PC10) e SEL1 (PA15) escolhem o canal:

| Posição | SEL1 | SEL0 | SW5, lida em PC2 | SW6, lida em PB1 |
| --- | --- | --- | --- | --- |
| 0, a de hoje | 0 | 0 | OUT1, comando IN7, que não chega ao STM32 | PA10, OUT4 |
| 1 | 0 | 1 | PC9, OUT2 | PA9, OUT5 |
| 2 | 1 | 0 | PC12 (relé), OUT3 | PB13, OUT6 |
| 3 | 1 | 1 | PC11, OUT0 | PA8, OUT7 |

O número da posição supõe a ordem normal, canal = SEL1 SEL0. Os chips B1 e B2 são
VNQ9025AJ, confirmado pelo Diogo.

Sensores (B17, lida em PC3): os 4 canais estão em paralelo e o seletor está no GND, então só o canal 0 é medido. O total é
perto de 4 vezes a leitura, se a corrente se dividir igual. A calibração tem de ser feita com a corrente total.

### A troca do seletor

SEL0 e SEL1 são também os das SW1 a SW4, que são a proteção. Por isso o seletor fica na posição 0 e só visita as outras
([adc_manager.c](../Core/App/Adc/adc_manager.c)):

| Período de 10 ms | Seletor | SW5 e SW6 | SW1 a SW4 |
| --- | --- | --- | --- |
| Normal, cerca de 30 seguidos | 0 | Canal 0 | Valem |
| 1º da visita | Muda para 1, 2 ou 3 | Descartadas | Descartadas |
| 2º | 1, 2 ou 3 | **Guardadas** | Descartadas |
| 3º | Volta para 0 | Descartadas | Descartadas |

São 3 visitas por segundo, uma posição em cada. O valor é a mediana das últimas 3 visitas, então demora de 2 a 3 s para
acompanhar uma mudança. Ele aparece na telemetria e no Pitwall, nos canais 0 a 3 da SW5 e da SW6.

Num período descartado a proteção não recebe amostras: o corte espera, sem zerar a contagem. O filtro e o aviso de
curto ficam como estavam:

```c
if (adcSwSkip[buf])
{
    for (uint8_t ch = 0; ch < ADC2_CHANNEL_COUNT; ch++)
        adcSw.validPerCycle[ch] = adcSw.offValidPerCycle[ch] = 0u;
    return;
}
```

O seletor não sai da posição 0 com alguma saída principal na partida, contando, em aviso ou esperando para tentar de
novo ([output_protection.c](../Core/App/Saidas/output_protection.c)). Enquanto isso durar, os canais 1 a 3 repetem o último valor.

Resultados na [simulação](../Testes/Simulacao/simulacao.c), com o código real e valores absurdos (0, 2500 e 4095) nas SW1
a SW4 durante as visitas:

| Teste | Resultado |
| --- | --- |
| 8 canais da SW5 e da SW6, com troca de valores no meio | Todos certos |
| Corrente a 85% do limite, com 0, 50 e 100% de duty | Nenhum corte, curto ou "sem leitura" falso |
| Curto em 340 instantes do ciclo, com corte em 100 ms | Corta entre 106 e 144 ms |
| O mesmo curto, começando durante a visita | Corta em até 140 ms |
| Sem visita no meio | Corta entre 105 e 114 ms |
| Ventoinha com soft start, 1,5 s de partida | Nenhuma visita |
| Ventoinha travada, 3 novas tentativas | Nenhuma visita até bloquear |
| Ruído, partidas, travas e curtos de antes | Mesmos cortes de antes |

Na simulação, o atraso máximo é de **30 ms**. O teste achou um erro na primeira versão: logo depois de cada nova tentativa, o seletor saía
da posição 0 por um instante. Sete erros colocados de propósito foram acusados: não descartar, descartar só o período do
meio, ler cedo demais, SEL0 e SEL1 trocados, ignorar a proteção, misturar com o canal 0 e visitar demais.

Resultados na placa de bancada, em 28/12/2026, só no USB, sem 12 V e sem carga (firmware `069a936`):

| Teste | Resultado |
| --- | --- |
| Quatro saídas a 50% por 2 minutos | Nenhum aviso, corte ou curto; 1209 pacotes, sem falha |
| Ritmo das trocas, em 40 s | Uma a cada 330 ms, 20 ms fora da posição 0, 30 ms descartados |
| SEL0 e SEL1 nos pinos durante a leitura | Certos nas 250 vezes, nas posições 1, 2 e 3 |
| SW1 a SW4 no 1º, 2º e 3º período depois de uma troca | Nas mesmas faixas dos outros períodos |
| Mensagens CAN em loopback | 43 de 43 |
| Curto simulado, corte em 100 ms, sem troca no meio | 125 curtos: 88 a 101 ms |
| Curto simulado, com uma troca no meio | 13 curtos: 111 a 131 ms. Mais um sem medida confiável |
| Configuração e bootloader no fim | Iguais aos do começo |

O tempo do corte foi lido pelo ST-Link, com erro de uns 3 ms. De 160 curtos, 139 foram medidos: os outros caíram em
buracos da gravação ou fora dela. A corrente simulada entra no lugar da última leitura, então a contagem começa até 10 ms
antes e o corte pode sair em 88 ms com o ajuste em 100 ms. Com corrente de verdade isso não acontece.

**Os 147 ms:** um curto apareceu com esse tempo, mas a gravação parou 39 ms bem no começo dele, entre ler o relógio e
ler a corrente. O tempo real está entre 108 e 147 ms.

A simulação passou a mover a tarefa das saídas pelo período, como o `osDelay(10)` faz:

| 1200 curtos simulados no PC | Corta em |
| --- | --- |
| Sem troca no meio | 96 a 124 ms |
| Com troca no meio | 112 a 152 ms |

O pior caso com troca passa do pior sem troca em 28 ms, dentro dos 30 previstos. Testei também guardar a leitura boa
quando a tarefa pega dois períodos de uma vez. O pior caso não mudou, e a mudança ficou de fora.

As SW1 a SW3 da placa de bancada estão com o circuito solto e alternam entre dois níveis a cada 10 ms, com ou sem a
troca. Por isso a mediana da telemetria muda de um teste para outro. Só a SW4 serve de referência: 8 contagens antes e
depois.

Falta:

- [ ] Conferir a tabela do seletor na placa, com 12 V e uma corrente conhecida em cada saída.
- [ ] Repetir a medida do corte na placa, com o relógio lido também depois da corrente.
- [ ] Calibrar cada AlwaysOn, criar os campos dos sensores e ligar o envio.

**PC9:** alimenta a OUT2 e fica ligado o tempo todo. O bootloader o mantém desligado, e `MX_GPIO_Init` o liga. Nada mais
mexe nele, e ele não aparece na configuração, na telemetria nem no Pitwall.

## Na Megasquirt

Tela "CAN Receiving" do TunerStudio. Conta da MS3: `((valor × multiply) / divide) + add`.

| O que ler | Identifier | Offset | Size | Multiply, Divide, Add |
| --- | --- | --- | --- | --- |
| Contador | 102 | 0 | B1U | 1, 1, 0 |
| Estado geral | 102 | 1 | B1U | 1, 1, 0 |
| Sobrecorrente | 102 | 3 | B1U | 1, 1, 0 |
| Corrente da PC6, em 0,1 A | 103 | 2 | B2U | 1, 1, 0 |
| Temperatura do chip, em 0,1 °C | 105 | 0 | B2S | 1, 1, 0 |
| Tensão de 3,3 V, em mV | 105 | 2 | B2U | 1, 1, 0 |
| Tempo ligada, em segundos | 105 | 4 | B2U | 1, 1, 0 |

## A tarefa vigia

Tem a maior prioridade. A cada 100 ms confere se as saídas, os servos e a leitura de corrente rodaram. **Só avisa:
não reinicia a PDM e não liga nem desliga saída.** Cada tarefa marca o fim da sua volta com `Heartbeat_Alive`
([heartbeat.c](../Core/App/Vigia/heartbeat.c)):

```c
if (current != seen[i])
    missed[i] = 0u;
else if (missed[i] < HEARTBEAT_LIMIT)
    missed[i]++;
```

- **Limite de 10 voltas, cerca de 1 s.** Uma tarefa normal roda 10 vezes em cada volta da vigia.
- **Conta voltas, e não tempo.** Gravar a configuração para o processador, e a vigia para junto. Isso conta no
  máximo uma volta, então não vira alarme falso.
- **Uma tarefa presa em um laço para as de prioridade menor.** Servos presos aparecem como servos e saídas.
- Com uma tarefa parada, a UART passa na frente das outras. Sem isso o Pitwall ficaria sem resposta.
- Se a PDM travar inteira, a vigia também para. O sinal é a falta da 102.

## O envio não pode atrapalhar

| Situação | O que acontece |
| --- | --- |
| CAN que não iniciou | Nada é enviado |
| Ninguém confirma o recebimento | O chip tenta uma vez e descarta. Nada acumula |
| Barramento preso | A vigia cancela a mensagem antiga e põe a nova, sem esperar |
| Muitos erros de envio (bus-off) | O chip sai da CAN e para também de receber. Agora ele volta sozinho |

O último caso não existia quando a PDM só recebia. Sem a volta automática, as saídas ficariam presas no último
comando da Megasquirt. Mudou em [can.c](../Core/Src/can.c) e no `.ioc`:

```c
hcan1.Init.AutoBusOff = ENABLE;
```

## Firmware de teste com loopback

A CAN recebe o que ela mesma envia e não toca nos fios. **Nunca use no carro.** Só compila junto com a corrente
simulada, que marca a versão como de teste:

```powershell
cmake --preset Debug -B build/Loopback -DPDM_CORRENTE_SIMULADA=ON -DPDM_CAN_LOOPBACK=ON
cmake --build build/Loopback
```

O teste, em [test_can.py](../Testes/Placa/test_can.py), roda na placa virtual ou na placa:

```powershell
python Testes/Placa/test_can.py --virtual
python Testes/Placa/test_can.py COM4
```

A placa virtual roda o código C da PDM no PC, com o relógio, o ADC e a CAN simulados. Na placa, deixe os 12 V, os
7,2 V e os atuadores desligados: as saídas ligam. O teste troca a configuração e grava a original de volta no fim.

Neste firmware a entrada da CAN é o PB8 (PWM 5, do ESC), e não o PA11. Até em loopback o chip só inicia com a entrada
livre, e na bancada o transceptor sem energia prende o PA11 em 0 ([can.c](../Core/Src/can.c)). O firmware normal continua
no PA11.

O comando `0x1A` só existe neste firmware:

| Pedido | O que faz |
| --- | --- |
| `0`, tarefas | Prende as tarefas em um laço por 4 s |
| `1`, SWs | Finge curto com o +12 V |
| `2`, ID (u16), 8 bytes | Envia a mensagem, que volta como se fosse da Megasquirt |
| `3` | Zera as medidas |
| `4` | Lê MCR, BTR e ESR da CAN (u32), e da 102, da 103 e da 105 (u16): quantas, menor e maior intervalo, saltos |

## Resultados

### Na placa de bancada

28/12/2026, PDM e Nucleo no USB, sem 12 V, sem 7,2 V e sem atuador. **42 de 42**, em cerca de 1 min:

| O que | Resultado |
| --- | --- |
| Intervalo da 102 e da 103, por 10 s | 101 mensagens, todas a 100 ms, nenhum salto no contador |
| Intervalo da 105, por 10 s | 10 mensagens, todas a 1000 ms |
| 105 comparada com a telemetria | 27,0 °C, 3,241 V, 25 s |
| 1520, 1553 e 1572, 20 vezes cada, com a PDM enviando | Todas chegaram iguais |
| Tarefa de saídas presa em um laço por 4 s | Byte 4 = `001`, estado 4, e volta ao normal |
| Tarefa de servos presa | Byte 4 = `011`: ela para também as saídas |
| Leitura de corrente presa | Byte 4 = `101`: ela para também as saídas |
| A 102 com cada uma presa | Continuou a cada 100 ms, sem saltos |

A primeira tentativa falhou: nenhuma mensagem voltava, porque a CAN não iniciava com o PA11 em 0. Com o PB8 como
entrada, passou.

Depois gravei o firmware normal 1.1.0 (`081102f`):

| O que | Resultado |
| --- | --- |
| Versão pelo comando `0x18` | 10 de 10 respostas |
| Telemetria por 15 s | 151 pacotes, 0 perdidos, 0 com erro |
| Comando `0x19`, com a CAN sem iniciar | 50 de 50 respostas, nenhuma tarefa parada, 102 "ainda não saiu" |
| Bootloader e configuração | Iguais aos de antes, byte a byte |

Na bancada a CAN do firmware normal não inicia, então ele nem chega a tentar enviar. O envio sem ninguém confirmar só
foi testado no PC.

### No PC

- **Codificadores:** as 80 mil combinações de estado, tarefa e curto dão os bytes certos.
- **105 e 109:** temperatura de -40 a 125 °C, valores absurdos e sem leitura. Nenhum dá a volta.
- **Vigia:** as 7 combinações de tarefas paradas são avisadas na volta certa e somem quando a tarefa volta. Sem alarme
  falso com 100 gravações seguidas, com tarefa lenta e quando o contador estoura.
- **Envio:** sem CAN, sem confirmação, com barramento preso e com cancelamento lento, nunca acumula, e volta sozinho.
- **Placa virtual, com o mesmo script da placa:** 43 de 43, com a 109.
- **O script acusa erros:** com os bytes trocados, saídas fora de ordem, intervalo de 130 ms ou ID em hexadecimal, ele falha.

### Saída completa do script, na placa

| Teste | Esperado | Medido | Resultado |
| --- | --- | --- | --- |
| Modo da CAN | loopback sem tocar nos fios, uma tentativa por envio, volta sozinha do bus-off | MCR 0x00010050, BTR 0xC0050003 | ok |
| Mensagem 102 | ID padrão de 11 bits, 8 bytes | 8 bytes: f1 00 00 00 00 00 01 01 | ok |
| Mensagem 103 | ID padrão de 11 bits, 8 bytes | 8 bytes: 00 00 00 00 00 00 00 00 | ok |
| Mensagem 105 | ID padrão de 11 bits, 8 bytes | 8 bytes: 01 22 0c b8 00 18 00 00 | ok |
| 102 com tudo desligado | tudo em zero, e a versão nos bytes 6 e 7 | estado normal, bytes f1 00 00 00 00 00 01 01, versão 1.1 | ok |
| 103 sem calibração | zero | 00 00 00 00 00 00 00 00 | ok |
| 105 igual à telemetria | 28.0 °C, 3.245 V, 25 s | pela conta da MS3: 27.0 °C, 3.241 V, 25 s; bytes 01 0e 0c a9 00 19 00 00 | ok |
| Intervalo da 105, 10 s | 1 s, de 995 a 1005 ms | 10 mensagens, 1000 a 1000 ms | ok |
| Intervalo da 102, 10 s | 100 ms, de 95 a 105, contador sempre somando 1 | 101 mensagens, 100 a 100 ms, 0 saltos | ok |
| Intervalo da 103, 10 s | 100 ms, de 95 a 105, contador sempre somando 1 | 101 mensagens, 100 a 100 ms, 0 saltos | ok |
| 20 vezes 1520, 1553 e 1572, com a PDM enviando | todas chegam iguais, e a 102 não falha | {1520: 20, 1553: 20, 1572: 20}, 0 saltos na 102 | ok |
| Duty 30 na 1553 | a lógica da PDM usa o valor | 30% | ok |
| 1572 liga a PC7 | bit 0 do byte 2 da 102 | estado normal, bytes 7c 00 01 00 00 00 01 01 | ok |
| 1574 liga o relé PC12 | bit 6 do byte 2 | estado normal, bytes 7d 00 40 00 00 00 01 01 | ok |
| As duas desligadas | byte 2 em zero | estado normal, bytes 7e 00 00 00 00 00 01 01 | ok |
| Curto com o +12 V na SW1 | byte 5 = 0x01, estado aviso | estado aviso, bytes 7f 01 00 00 00 01 01 01 | ok |
| Curto com o +12 V na SW2 | byte 5 = 0x02, estado aviso | estado aviso, bytes 80 01 00 00 00 02 01 01 | ok |
| Curto com o +12 V na SW3 | byte 5 = 0x04, estado aviso | estado aviso, bytes 81 01 00 00 00 04 01 01 | ok |
| Curto com o +12 V na SW4 | byte 5 = 0x08, estado aviso | estado aviso, bytes 82 01 00 00 00 08 01 01 | ok |
| Só a PC7 ligada | byte 2 = 0x01 | estado normal, bytes 87 00 01 00 00 00 01 01 | ok |
| Só a PC6 ligada | byte 2 = 0x02 | estado normal, bytes 88 00 02 00 00 00 01 01 | ok |
| Só a PB14 ligada | byte 2 = 0x14 | estado normal, bytes 89 00 14 00 00 00 01 01 | ok |
| Só a PC8 ligada | byte 2 = 0x08 | estado normal, bytes 8a 00 08 00 00 00 01 01 | ok |
| 103 com uma corrente em cada saída | PC7 10.0 A, PC6 15.0 A, PB14 19.0 A, PC8 5.1 A | pela conta da MS3: PC7 10.0 A, PC6 15.0 A, PB14 19.0 A, PC8 5.1 A; bytes 00 64 00 96 00 be 00 33 | ok |
| Corte só na PC7 | estado cortada, byte 3 = 0x10, ela sai do byte 2 | estado cortada, bytes b7 02 1e 10 00 00 01 01 | ok |
| Corte só na PC6 | estado cortada, byte 3 = 0x20, ela sai do byte 2 | estado cortada, bytes cc 02 1d 20 00 00 01 01 | ok |
| Corte só na PB14 | estado cortada, byte 3 = 0x40, ela sai do byte 2 | estado cortada, bytes e1 02 0b 40 00 00 01 01 | ok |
| Corte só na PC8 | estado cortada, byte 3 = 0x80, ela sai do byte 2 | estado cortada, bytes f6 02 17 80 00 00 01 01 | ok |
| Corrente alta sem parar | estado bloqueada em PC7, PB14 e PC8 | estado bloqueada, bytes 26 03 00 f0 00 00 01 01 | ok |
| Depois de rearmar | volta ao normal | estado normal, bytes 3a 00 00 00 00 00 01 01 | ok |
| Aviso só na PC7 | estado aviso, byte 3 = 0x01, todas ligadas | estado aviso, bytes 69 01 1f 01 00 00 01 01 | ok |
| Aviso só na PC6 | estado aviso, byte 3 = 0x02, todas ligadas | estado aviso, bytes 7e 01 1f 02 00 00 01 01 | ok |
| Aviso só na PB14 | estado aviso, byte 3 = 0x04, todas ligadas | estado aviso, bytes 93 01 1f 04 00 00 01 01 | ok |
| Aviso só na PC8 | estado aviso, byte 3 = 0x08, todas ligadas | estado aviso, bytes a8 01 1f 08 00 00 01 01 | ok |
| Vigia depois de gravar a configuração | nenhum alarme falso desde que a PDM ligou | paradas 0, já pararam 0, envio 1 | ok |
| Tarefa presa: saídas | estado tarefa parada, byte 4 = 001, e o comando 0x19 igual | estado tarefa parada, bytes dd 04 00 00 01 00 01 01, 0x19 diz 001 | ok |
| A tarefa saídas volta | estado normal, e a 102 não parou de sair | estado normal, bytes fb 00 00 00 00 00 01 01, intervalo de 100 a 100 ms, 0 saltos | ok |
| Tarefa presa: servos | estado tarefa parada, byte 4 = 011, e o comando 0x19 igual | estado tarefa parada, bytes 06 04 00 00 03 00 01 01, 0x19 diz 011 | ok |
| A tarefa servos volta | estado normal, e a 102 não parou de sair | estado normal, bytes 24 00 00 00 00 00 01 01, intervalo de 100 a 100 ms, 0 saltos | ok |
| Tarefa presa: leitura de corrente | estado tarefa parada, byte 4 = 101, e o comando 0x19 igual | estado tarefa parada, bytes 2f 04 00 00 05 00 01 01, 0x19 diz 101 | ok |
| A tarefa leitura de corrente volta | estado normal, e a 102 não parou de sair | estado normal, bytes 4d 00 00 00 00 00 01 01, intervalo de 100 a 100 ms, 0 saltos | ok |
| Configuração original de volta | igual à do começo | comparada byte a byte | ok |

O loopback não testa os fios, o transceptor, a velocidade e a volta do bus-off.

Ainda falta:

- [ ] No carro: a Megasquirt lendo a 102, e a CAN voltando depois de um curto entre os fios dela.
- [ ] Calibrar e ligar a 103.
- [ ] Terminar a 109. As opcionais 104, 106, 107 e 108 não foram escolhidas.
