# Mensagens CAN da PDM

O que a PDM envia, como a Megasquirt lê e como o envio foi testado. O que ela recebe está em
[ARQUITETURA.md](ARQUITETURA.md#4-do-can-até-a-saída).

**Estado em 28/12/2026:** testado no PC. Falta a placa de bancada em loopback e a CAN do carro.

| ID (decimal) | Conteúdo | Intervalo | Enviada? |
| --- | --- | --- | --- |
| 102 | Estado da PDM e heartbeat | 100 ms | Sim |
| 103 | Corrente das quatro saídas | 100 ms | Só depois da calibração |
| 105 | Temperatura do chip, 3,3 V e tempo ligada | 1 s | Sim |
| 109 | Corrente das AlwaysOn e dos sensores | 1 s | Não: só os bytes estão prontos |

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
#define PDM_CAN_SEND_CURRENTS 0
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
`PdmMessages_AlwaysOn` monta os bytes, mas nada é enviado. Hoje a PDM só lê o canal 0 da SW5 e da SW6 e a corrente
dos sensores, em contagens. Falta:

- [ ] Saber no esquemático qual canal da SW5 e da SW6 é cada pino. O código e o `.ioc` não dizem.
- [ ] Achar a sexta leitura: SW5 e SW6 têm 4 canais e os sensores mais 1, e a 109 tem 6 valores.
- [ ] Alternar SEL0 para ler o canal 1. Os mesmos fios mudam também as SW1 a SW4, que são a proteção.
- [ ] Calibrar e guardar o zero e os ampères por contagem na configuração.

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

O comando `0x1A` só existe neste firmware:

| Pedido | O que faz |
| --- | --- |
| `0`, tarefas | Prende as tarefas em um laço por 4 s |
| `1`, SWs | Finge curto com o +12 V |
| `2`, ID (u16), 8 bytes | Envia a mensagem, que volta como se fosse da Megasquirt |
| `3` | Zera as medidas |
| `4` | Lê MCR, BTR e ESR da CAN (u32), e da 102, da 103 e da 105 (u16): quantas, menor e maior intervalo, saltos |

## Resultados

28/12/2026, no PC:

- **Codificadores:** as 80 mil combinações de estado, tarefa e curto dão os bytes certos.
- **105 e 109:** temperatura de -40 a 125 °C, valores absurdos e sem leitura. Nenhum dá a volta.
- **Vigia:** as 7 combinações de tarefas paradas são avisadas na volta certa e somem quando a tarefa volta. Sem alarme
  falso com 100 gravações seguidas, com tarefa lenta e quando o contador estoura.
- **Envio:** sem CAN, sem confirmação, com barramento preso e com cancelamento lento, nunca acumula, e volta sozinho.
- **Placa virtual, com o mesmo script da placa:** 42 de 42.
- **O script acusa erros:** com os bytes trocados, saídas fora de ordem, intervalo de 130 ms ou ID em hexadecimal, ele falha.

Resultado do script na placa virtual:

| Teste | Esperado | Medido | Resultado |
| --- | --- | --- | --- |
| Modo da CAN | loopback sem tocar nos fios, uma tentativa por envio, volta sozinha do bus-off | MCR 0x00000050, BTR 0xC0000000 | ok |
| Mensagem 102 | ID padrão de 11 bits, 8 bytes | 8 bytes: 0b 00 00 00 00 00 01 01 | ok |
| Mensagem 103 | ID padrão de 11 bits, 8 bytes | 8 bytes: 00 00 00 00 00 00 00 00 | ok |
| Mensagem 105 | ID padrão de 11 bits, 8 bytes | 8 bytes: ff 83 0c e1 00 01 00 00 | ok |
| 102 com tudo desligado | tudo em zero, e a versão nos bytes 6 e 7 | estado normal, bytes 0b 00 00 00 00 00 01 01, versão 1.1 | ok |
| 103 sem calibração | zero | 00 00 00 00 00 00 00 00 | ok |
| 105 igual à telemetria | -12.5 °C, 3.297 V, 2 s | pela conta da MS3: -12.5 °C, 3.297 V, 2 s; bytes ff 83 0c e1 00 02 00 00 | ok |
| Intervalo da 105, 10 s | 1 s, de 995 a 1005 ms | 10 mensagens, 1000 a 1000 ms | ok |
| Intervalo da 102, 10 s | 100 ms, de 95 a 105, contador sempre somando 1 | 100 mensagens, 100 a 100 ms, 0 saltos | ok |
| Intervalo da 103, 10 s | 100 ms, de 95 a 105, contador sempre somando 1 | 100 mensagens, 100 a 100 ms, 0 saltos | ok |
| 20 vezes 1520, 1553 e 1572, com a PDM enviando | todas chegam iguais, e a 102 não falha | {1520: 20, 1553: 20, 1572: 20}, 0 saltos na 102 | ok |
| Duty 30 na 1553 | a lógica da PDM usa o valor | 30% | ok |
| 1572 liga a PC7 | bit 0 do byte 2 da 102 | estado normal, bytes 8d 00 01 00 00 00 01 01 | ok |
| 1574 liga o relé PC12 | bit 6 do byte 2 | estado normal, bytes 8e 00 40 00 00 00 01 01 | ok |
| As duas desligadas | byte 2 em zero | estado normal, bytes 8f 00 00 00 00 00 01 01 | ok |
| Curto com o +12 V na SW1 | byte 5 = 0x01, estado aviso | estado aviso, bytes 90 01 00 00 00 01 01 01 | ok |
| Curto com o +12 V na SW2 | byte 5 = 0x02, estado aviso | estado aviso, bytes 91 01 00 00 00 02 01 01 | ok |
| Curto com o +12 V na SW3 | byte 5 = 0x04, estado aviso | estado aviso, bytes 92 01 00 00 00 04 01 01 | ok |
| Curto com o +12 V na SW4 | byte 5 = 0x08, estado aviso | estado aviso, bytes 93 01 00 00 00 08 01 01 | ok |
| Só a PC7 ligada | byte 2 = 0x01 | estado normal, bytes 94 00 01 00 00 00 01 01 | ok |
| Só a PC6 ligada | byte 2 = 0x02 | estado normal, bytes 95 00 02 00 00 00 01 01 | ok |
| Só a PB14 ligada | byte 2 = 0x14 | estado normal, bytes 96 00 14 00 00 00 01 01 | ok |
| Só a PC8 ligada | byte 2 = 0x08 | estado normal, bytes 97 00 08 00 00 00 01 01 | ok |
| 103 com uma corrente em cada saída | PC7 10.0 A, PC6 15.0 A, PB14 19.0 A, PC8 5.1 A | pela conta da MS3: PC7 10.0 A, PC6 15.0 A, PB14 19.0 A, PC8 5.1 A; bytes 00 64 00 96 00 be 00 33 | ok |
| Corte só na PC7 | estado cortada, byte 3 = 0x10, ela sai do byte 2 | estado cortada, bytes c3 02 1e 10 00 00 01 01 | ok |
| Corte só na PC6 | estado cortada, byte 3 = 0x20, ela sai do byte 2 | estado cortada, bytes d7 02 1d 20 00 00 01 01 | ok |
| Corte só na PB14 | estado cortada, byte 3 = 0x40, ela sai do byte 2 | estado cortada, bytes eb 02 0b 40 00 00 01 01 | ok |
| Corte só na PC8 | estado cortada, byte 3 = 0x80, ela sai do byte 2 | estado cortada, bytes ff 02 17 80 00 00 01 01 | ok |
| Corrente alta sem parar | estado bloqueada em PC7, PB14 e PC8 | estado bloqueada, bytes 2e 03 00 f0 00 00 01 01 | ok |
| Depois de rearmar | volta ao normal | estado normal, bytes 41 00 00 00 00 00 01 01 | ok |
| Aviso só na PC7 | estado aviso, byte 3 = 0x01, todas ligadas | estado aviso, bytes 6c 01 1f 01 00 00 01 01 | ok |
| Aviso só na PC6 | estado aviso, byte 3 = 0x02, todas ligadas | estado aviso, bytes 80 01 1f 02 00 00 01 01 | ok |
| Aviso só na PB14 | estado aviso, byte 3 = 0x04, todas ligadas | estado aviso, bytes 95 01 1f 04 00 00 01 01 | ok |
| Aviso só na PC8 | estado aviso, byte 3 = 0x08, todas ligadas | estado aviso, bytes aa 01 1f 08 00 00 01 01 | ok |
| Vigia depois de gravar a configuração | nenhum alarme falso desde que a PDM ligou | paradas 0, já pararam 0, envio 1 | ok |
| Tarefa presa: saídas | estado tarefa parada, byte 4 = 001, e o comando 0x19 igual | estado tarefa parada, bytes de 04 00 00 01 00 01 01, 0x19 diz 001 | ok |
| A tarefa saídas volta | estado normal, e a 102 não parou de sair | estado normal, bytes fc 00 00 00 00 00 01 01, intervalo de 100 a 100 ms, 0 saltos | ok |
| Tarefa presa: servos | estado tarefa parada, byte 4 = 011, e o comando 0x19 igual | estado tarefa parada, bytes 07 04 00 00 03 00 01 01, 0x19 diz 011 | ok |
| A tarefa servos volta | estado normal, e a 102 não parou de sair | estado normal, bytes 25 00 00 00 00 00 01 01, intervalo de 100 a 100 ms, 0 saltos | ok |
| Tarefa presa: leitura de corrente | estado tarefa parada, byte 4 = 101, e o comando 0x19 igual | estado tarefa parada, bytes 30 04 00 00 05 00 01 01, 0x19 diz 101 | ok |
| A tarefa leitura de corrente volta | estado normal, e a 102 não parou de sair | estado normal, bytes 4e 00 00 00 00 00 01 01, intervalo de 100 a 100 ms, 0 saltos | ok |
| Configuração original de volta | igual à do começo | comparada byte a byte | ok |

**O que a placa virtual não prova:** intervalo e prioridade de verdade, a tarefa presa no processador e os registradores da
CAN. Isso é o teste na placa. O loopback também não testa os fios, o transceptor, a velocidade e a volta do bus-off.

Ainda falta:

- [ ] Rodar `test_can.py` na placa de bancada com o firmware de loopback.
- [ ] No carro: a Megasquirt lendo a 102, e a CAN voltando depois de um curto entre os fios dela.
- [ ] Calibrar e ligar a 103.
- [ ] Terminar a 109. As opcionais 104, 106, 107 e 108 não foram escolhidas.
