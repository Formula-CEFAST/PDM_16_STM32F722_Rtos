# Arquitetura da PDM F722

Como o firmware funciona hoje na branch `Config`: do CAN até o pino, da UART até o PC e do reset até a
aplicação. Os trechos são do código real. `/* ... */` marca linhas cortadas.

Formato de cada comando da UART: [Uart/README.md](../Uart/README.md). Como atualizar a placa:
[Bootloader/README.md](../Bootloader/README.md). Telas do PC: `meu-app-config/docs/PDM.md`, no
[Pitwall](https://github.com/Diogo-Pedrosa/Pitwall/blob/pdm-ao-vivo/meu-app-config/docs/PDM.md).

1. [Visão geral](#1-visão-geral)
2. [O que foi feito](#2-o-que-foi-feito)
3. [Tarefas e interrupções](#3-tarefas-e-interrupções)
4. [Do CAN até a saída](#4-do-can-até-a-saída)
5. [Configuração](#5-configuração)
6. [Configuração na Flash](#6-configuração-na-flash)
7. [UART](#7-uart)
8. [Bootloader](#8-bootloader)
9. [Leitura das correntes](#9-leitura-das-correntes)
10. [Como mudar as coisas](#10-como-mudar-as-coisas)
11. [O que foi testado e o que falta](#11-o-que-foi-testado-e-o-que-falta)

## 1. Visão geral

```mermaid
flowchart LR
    ECU["Megasquirt<br/>CAN 1 Mbit/s<br/>PA11, PA12"] --> APP
    subgraph PDM["PDM, STM32F722"]
        BOOT["Bootloader<br/>32 KB"] --> APP["Aplicação<br/>FreeRTOS"]
        CFG[("Configuração<br/>setor 2 da Flash")] <--> APP
    end
    APP -->|PWM| OUT["Saídas de potência<br/>PC7, PC6, PB14, PC8"]
    APP -->|"liga e desliga"| RELE["Relé do alternador<br/>PC12"]
    APP -->|pulso| SERVO["Servos e ESC"]
    OUT -->|"corrente"| ADC["ADC1 e ADC2"] --> APP
    PC["PC<br/>Pitwall ou AtualizarPDM"] <-->|"UART4, 115200<br/>PA0, PA1"| APP
    PC <-->|"mesma UART"| BOOT
```

A mesma UART serve para atualizar o firmware, ver os dados ao vivo, testar saídas e mudar a configuração.

| Pino | Nome | Canal | Quem comanda |
| --- | --- | --- | --- |
| PC7 | HighCurrent_1 | 2 | Lógica ou Generic PWM 3 |
| PC6 | MediumCurrent_2 | 3 | Lógica ou Generic PWM 4 |
| PB14, com PB12 junto | BUCK_1 e BUCK_2 | 4 | Lógica ou Generic PWM 5 |
| PC8 | HighCurrent_2 | 5 | Lógica ou Generic PWM 6 |
| PC12 | Relé do alternador | 7 | Lógica, só liga e desliga |
| PB11, PB10 | Servos 1 e 2 | 0 | Generic PWM 1 |
| PB9, PB7, PB8 | PWM 1, 2 e 5 (ESC) | 1 | Generic PWM 2 |
| PB15 | MediumCurrent_1 | | Mantida em zero no código (`force_zero`) |
| PB13, PA8, PA9, PA10, PC11, PC9 | AlwaysOn | | Sempre ligadas, ou lógica se tiver condição |

O canal é a posição em `genericPWMDuty` e `canOutStatus`. Quem comanda cada saída é o padrão de fábrica, e
pode ser mudado pelo Pitwall.

### Onde fica cada parte

| Pasta | O que tem |
| --- | --- |
| `Core/App/Adc/` | Leitura das correntes e tensões |
| `Core/App/Can/` | Recepção e envio da CAN, e lista de mensagens |
| `Core/App/Saidas/` | Lógica, PWM, relé, AlwaysOn e servos |
| `Core/App/Config/` | Configuração padrão e gravação na Flash |
| `Core/App/Uart/` | Comandos trocados com o PC |
| `Core/App/Vigia/` | Tarefa que avisa quando outra trava |
| `Core/App/BootProtocol/` | Formato das mensagens, igual na aplicação e no bootloader |
| `Core/App/app_data` | Valores que as tarefas dividem |
| `Bootloader/` | Bootloader e o programa de atualização |
| `Testes/` | Testes da aplicação no PC |
| `Uart/` | Formato dos comandos e leitor de exemplo em Python |

O código da PDM fica dentro de `Core/` porque o CubeIDE só compila o que está lá. Para incluir um arquivo de
outra pasta, use o nome dela: `#include "Can/can_monitor.h"`.

## 2. O que foi feito

| Branch | O que tem | Está na `Config`? |
| --- | --- | --- |
| `SoftStart` | O soft start não recomeça mais depois de chegar em 100% | Sim, e também na `master` |
| `Bootloader` | Atualização pela UART, com um comando ou uma janela no PC | Sim |
| `Uart` | Telemetria, modo de teste das saídas e lista de mensagens CAN | Sim |
| `CanStart` | A CAN tenta iniciar de novo até conseguir | Sim |
| `Config` | Lógica por saída e configuração gravada na Flash | É ela |

A `master` ainda não tem bootloader e é gravada em `0x08000000`. **Gravar a `master` em uma placa com
bootloader apaga o bootloader.**

## 3. Tarefas e interrupções

```mermaid
flowchart TB
    subgraph IRQ["Interrupções"]
        I1["CAN RX"]
        I2["DMA do ADC1 e do ADC2"]
        I3["UART4: fim de recepção e envio"]
    end
    subgraph TASKS["Tarefas, da maior para a menor prioridade"]
        T0["heartbeat, Realtime<br/>vigia e mensagens da CAN, a cada 100 ms"]
        T1["servoTask, High<br/>servos e ESC, a cada 10 ms"]
        T2["adcSwTask, High<br/>corrente das smart switches"]
        T3["defaultTask, Normal<br/>saídas e relé, a cada 10 ms"]
        T4["myTask02, Low7<br/>inicia a CAN"]
        T5["uartLink, Low<br/>comandos e telemetria"]
    end
    I1 -->|"valores lidos da CAN"| T3
    I2 -->|"fim do período"| T2
    I3 -->|"chegou um pedido"| T5
```

A UART tem a menor prioridade: conversar com o PC não atrasa as saídas. A exceção é gravar a
configuração, que para o processador e por isso só é aceita com as saídas desligadas.

A CAN é iniciada em uma tarefa própria. O HAL desiste depois de 10 ms se o barramento não estiver livre,
então a tarefa tenta de novo a cada 100 ms ([can_manager.c](../Core/App/Can/can_manager.c)):

```c
while (HAL_CAN_Start(&hcan1) != HAL_OK)
{
  osDelay(100);
  HAL_CAN_Init(&hcan1);
}
```

A tarefa vigia confere se as outras rodaram e envia o estado da PDM na mensagem 102. Ela só avisa. Bytes,
regras e testes: [CAN.md](CAN.md).

## 4. Do CAN até a saída

```mermaid
flowchart LR
    ISR["Interrupção da CAN<br/>OutputLogic_OnFrame"] -->|rawValue| UC["UpdateCommands<br/>a cada 10 ms"]
    UC -->|"condições"| L["canOutStatus"]
    UC -->|"duty"| D["genericPWMDuty"]
    L --> G["GetOutputPWM"]
    D --> G
    TEST["Modo de teste<br/>pela UART"] --> G
    G --> TIM["Ajuste para o ADC,<br/>timer e pino"]
    D --> S["Servos e ESC"]
    D --> R["Relé PC12"]
```

**1. A interrupção guarda o valor** ([output_logic.c](../Core/App/Saidas/output_logic.c)). Ela só extrai o número da
mensagem. A escala e as condições ficam para a tarefa.

```c
switch (input->type)
{
case CAN_BIT: rawValue[i] = (p[0] >> input->bit) & 1;              break;
case CAN_U8:  rawValue[i] = p[0];                                  break;
/* ... */
case CAN_S16: rawValue[i] = (int16_t)((p[0] << 8) | p[1]);         break;
default:      continue;
}
received[i] = true;
```

**2. A tarefa avalia as condições.** `ABOVE` e `BELOW` têm um valor para ligar e outro para desligar, para a
saída não ficar ligando e desligando perto do limite.

```c
case COMPARE_ABOVE:     return value > condition->on_value || (wasOn && value > condition->off_value);
case COMPARE_BELOW:     return value < condition->on_value || (wasOn && value < condition->off_value);
```

Exemplo: ventoinha que liga acima de 95 °C e desliga em 88 °C. Entre os dois, ela fica como estava.
Uma entrada que nunca chegou pela CAN deixa a condição falsa. Se a CAN parar depois, vale o último valor.

**3. `UpdateCommands` preenche os dois vetores** ([output_control.c](../Core/App/Saidas/output_control.c)):

```c
(void)OutputLogic_GetDuty(pdmConfig.outputs[i].duty_input, &genericPWMDuty[channel]);
canOutStatus[channel] = on ? 1u : 0u;
```

**4. `GetOutputPWM` escolhe quem manda:**

```mermaid
flowchart TB
    A{"Modo de teste ativo<br/>neste canal?"} -->|sim| T["Duty do PC<br/>limitado pela rampa"]
    A -->|não| B{"Lógica verdadeira?"}
    B -->|sim| O["on_duty<br/>limitado pela rampa"]
    B -->|não| P["Generic PWM recebido<br/>sem rampa"]
```

```c
if (canOutStatus[ch])
{
    const uint8_t ramp = CanSoftStartPercent(ch, &driver_CfgParam[ch], canOutStatus[ch]);
    driver_CfgParam[ch].current_duty = (onDuty[ch] < ramp) ? onDuty[ch] : ramp;
    return (uint16_t)DutyPercentToPwm(driver_CfgParam[ch].current_duty);
}
```

O soft start é uma rampa de 0 a 100% em 1 s. Com `soft_start` desligado, a rampa já começa em 100%.

**5. Ajuste para o ADC.** Se a saída fosse desligar no meio da leitura do ADC1, o instante de desligar é
empurrado para a borda mais próxima da janela de leitura (`ClampPwmOutsideAdcWindow`).

**6. Sobrecorrente.** Antes de escrever no timer, `Protect` entrega a cada saída a corrente do último período
do ADC2 ([output_protection.c](../Core/App/Saidas/output_protection.c)). A decisão de cortar, tentar de novo e
bloquear fica em [overcurrent.c](../Core/App/Saidas/overcurrent.c).

| Saída | Atuador | Leitura |
| --- | --- | --- |
| PC7 | Bomba de água | SW3 |
| PC6 | Bomba de combustível | SW2 |
| PB14 e PB12 | Servos | SW4, só a corrente da PB14 |
| PC8 | Ventoinha | SW1 |

**O padrão só avisa e não desliga nada.** As regras, os ajustes, os testes e os resultados estão em
[SOBRECORRENTE.md](SOBRECORRENTE.md).

## 5. Configuração

Tudo que pode mudar sem mexer na placa fica em um `struct` só,
[pdm_config.h](../Core/App/Config/pdm_config.h). O mesmo bloco de 2360 bytes vai para a Flash e para o Pitwall.

```mermaid
classDiagram
    class PdmConfig {
        inputs[32]
        outputs[11]
        servo_input, esc_input
        servo_period_ms, esc_period_ms
        servos[5]: pulse_0_us, pulse_100_us
    }
    class Config_CanInput {
        id, type, byte, bit
        scale, offset
        name
    }
    class Config_Output {
        conditions[4]
        any, on_duty, duty_input
        soft_start
        protection, max_current, max_retry
        amps_per_count, adc_zero
        start_ms, trip_ms, retry_delay_ms
        name
    }
    class Config_Condition {
        input
        compare
        on_value, off_value
    }
    PdmConfig --> Config_CanInput
    PdmConfig --> Config_Output
    Config_Output --> Config_Condition
    Config_Condition ..> Config_CanInput : índice
```

- **Entrada:** de onde ler o valor na CAN. O resultado é `lido * scale + offset`.
- **Saída:** até 4 condições, com `any` = 1 para OU e 0 para E. Verdadeira, usa `on_duty`. Falsa, usa o duty
  da entrada `duty_input`.

- **Servos e ESC:** pulso em 0% e em 100% de cada sinal, e a frequência de cada grupo. Limites e motivos:
  [SERVOS.md](SERVOS.md).
- **AlwaysOn:** sem nenhuma condição, fica sempre ligada. Com condição, segue só a lógica, sem duty nem soft
  start. O relé também é assim, mas sem condição ele fica desligado.

```c
if (used == 0u)
    return output >= OUT_FIRST_ALWAYS_ON;
return config->any ? on > 0u : on == used;
```

Os pinos das AlwaysOn começam desligados. Logo depois de iniciar os periféricos, e antes da CAN,
`Outputs_LoadConfig` lê a configuração e liga as que ficam sempre ligadas
([output_control.c](../Core/App/Saidas/output_control.c)). Assim, uma AlwaysOn com condição não pisca na partida:

```c
void Outputs_LoadConfig(void)
{
    (void)ConfigStore_Load(&pdmConfig);        /* sem nada gravado, fica o padrao */
    UpdateAlwaysOn();
}
```

**A saída que alimenta a Megasquirt precisa ficar sem condição.** Sem energia ela não envia a mensagem, e a
saída nunca liga.

O padrão fica em [pdm_config.c](../Core/App/Config/pdm_config.c) e segue o
[documento da Megasquirt](https://www.msextra.com/doc/pdf/Megasquirt_CAN_Broadcast.pdf) com ID inicial 1520:

```c
[IN_PWM3]        = { .name = "Generic PWM 3",
                     .id = 1553u, .type = CAN_U8,  .byte = 2u, .scale = 1.0f },
/* ... */
[OUT_PC7]  = { .name = "HighCurrent_1",
                     .conditions = BIT_ON(IN_CANOUT_PC7), .on_duty = 100u, .duty_input = IN_PWM3,
```

Ou seja: a PC7 segue o Generic PWM 3 e vai a 100% quando o bit 2 do CAN output (1572, byte 2) liga.

## 6. Configuração na Flash

```text
0x08000000  Setores 0 e 1    32 KB   Bootloader
0x08008000  Setor 2          16 KB   Configuração, 6 gravações de 2352 bytes
0x0800C000  Setor 3          16 KB   Metadados da aplicação
0x08010000  Setores 4 a 7   448 KB   Aplicação
0x08080000  Fim
```

Um setor só pode ser apagado inteiro. Por isso cada gravação usa a próxima posição livre, e o setor só é
apagado quando enche:

```mermaid
flowchart LR
    subgraph S2["Setor 2"]
        R1["1<br/>antiga"] --- R2["2<br/>antiga"] --- R3["3<br/>em uso"] --- R4["4<br/>livre"] --- R9["5 a 7<br/>livres"]
    end
    NEW["Nova gravação"] --> R4
```

**Ao ligar**, vale a última gravação correta. Sem nenhuma, fica o padrão
([config_store.c](../Core/App/Config/config_store.c)):

```c
for (uint32_t i = RECORD_COUNT; i-- > 0u; )
{
    if (IsValid(RecordAt(i)))
    {
        *config = RecordAt(i)->config;
        return true;
    }
}
return false;
```

`IsValid` confere a marca final, a versão, o CRC e os limites de cada campo. A marca é a última palavra
gravada, então uma gravação cortada no meio nunca vale:

| A energia cai | O que vale ao religar |
| --- | --- |
| Durante a gravação | A configuração anterior |
| Enquanto o setor cheio é apagado, 1 vez a cada 6 gravações | A configuração padrão |

**Gravar pelo Pitwall:**

```mermaid
sequenceDiagram
    participant P as Pitwall
    participant U as config_link
    participant F as Flash
    loop 9 partes de até 240 bytes
        P->>U: 0x14, posição e dados
        U-->>P: certo, guardado só na RAM
    end
    P->>U: 0x15, versão, tamanho e CRC32
    U->>U: confere CRC e limites
    U->>U: para as tarefas e vê se há saída ligada
    U->>F: grava e lê de volta
    U->>U: passa a usar a nova configuração
    U-->>P: certo, ou o motivo da recusa
    P->>U: 0x13, lê tudo de volta e compara
```

A checagem das saídas e a gravação acontecem com as tarefas paradas
([config_link.c](../Core/App/Uart/config_link.c)):

```c
vTaskSuspendAll();
if (!BootService_AnyOutputActive())
{
    status = ConfigStore_Save(&received) ? STATUS_OK : STATUS_FLASH;
    if (status == STATUS_OK)
        Outputs_ApplyConfig(&received);
}
(void)xTaskResumeAll();
```

Contam como saída ligada também o relé do alternador e qualquer duty diferente de zero recebido para os
servos ou o ESC. As AlwaysOn não contam. Uma AlwaysOn com condição desliga ao gravar e só volta quando a
mensagem chegar de novo.

Atualizar o firmware não mexe no setor 2. Se `CONFIG_VERSION` mudar, as gravações antigas são ignoradas.
A versão 2 trouxe as AlwaysOn, a 3, a sobrecorrente, a 4, a PC9, e a 5, os pulsos e a frequência dos servos.

As versões 3 e 4 são a exceção: elas são aproveitadas. Os servos entram com os pulsos de fábrica a 50 Hz e, na 3, a
PC9 entra sempre ligada, como era
([pdm_config.c](../Core/App/Config/pdm_config.c)). Nada é regravado até o próximo Gravar na PDM:

```c
memcpy(config, old, before);
config->outputs[OUT_ON_C9] = alwaysOnC9;
memcpy(&config->servo_input, &old[before], CONFIG_V3_SIZE - before);
SetDefaultServos(config);
```

| Teste no PC ([test_config_store.c](../Testes/test_config_store.c)) | Resultado |
| --- | --- |
| Setor com 1 a 7 gravações da versão 3, ou 1 a 6 da 4 | Vale a última, igual byte a byte, com o padrão no que faltava |
| Versões 3 e 4 no mesmo setor | Vale a gravada por último |
| Queda de energia na primeira gravação nova | Vale a antiga. Com o setor cheio (6 ou 7 antigas da versão 3, ou 6 da 4), volta ao padrão |
| Volta ao firmware antigo, grava, e instala o novo de novo | Vale a mais nova |
| Gravação antiga alterada | Ignorada |

Voltar ao firmware antigo ignora as gravações mais novas: vale a última que ele entende e ainda estiver no setor, ou o
padrão. Antes disso, use Salvar versão no Pitwall.

## 7. UART

Bootloader e aplicação usam o mesmo quadro, com o código em `Core/App/BootProtocol/`:

```text
AA 55 | versão | comando | sequência (2) | tamanho (2) | dados, até 256 | CRC32 (4)
```

A resposta repete a sequência e soma `0x80` ao comando.

| Comando | O que faz | Quem atende |
| --- | --- | --- |
| `0x01`, `0x03`, `0x04`, `0x05` | Informações, começar, enviar e terminar a atualização | Bootloader |
| `0x06` | Reset, ou ir para o bootloader | Os dois |
| `0x10` | Telemetria | `telemetry.c` |
| `0x11` | Modo de teste das saídas | `output_test.c` |
| `0x12` | Lista de mensagens CAN | `can_list.c` |
| `0x13`, `0x14`, `0x15` | Ler, enviar e gravar a configuração | `config_link.c` |
| `0x16` | Rearmar uma saída cortada ou limpar o histórico | `protection_link.c` |
| `0x17` | Corrente simulada, só no firmware de teste | `current_sim.c` |
| `0x18` | Versão do firmware | `version_link.c` |
| `0x19` | Tarefa travada | `heartbeat_link.c` |
| `0x1A` | Testes da CAN, só no firmware com loopback | `can_test.c` |

```mermaid
flowchart LR
    RX["PA1, RX"] --> DMA["DMA circular<br/>512 bytes"] --> TK["Tarefa uartLink"]
    IDLE["Interrupção:<br/>o PC parou de enviar"] -.->|acorda| TK
    TK --> CHK["Confere o quadro<br/>e o CRC"] --> CMD["Trata o comando"]
    CMD --> TX["Interrupção de envio"] --> PA0["PA0, TX"]
```

A recepção usa DMA porque a interrupção do ADC1 demora mais que um byte. Recebendo por interrupção, a PDM
perdia cerca de 0,6% dos bytes.

**Telemetria:** 119 bytes a cada 100 ms, só enquanto o PC pede. Sem pedido por 3 s, ela para.

**Modo de teste:** as travas ficam na PDM, para valerem mesmo se o PC travar
([output_test.c](../Core/App/Uart/output_test.c)):

```c
taskENTER_CRITICAL();
if (active && (HAL_GetTick() - lastCommand) >= OUTPUT_TEST_TIMEOUT_MS)
    active = false;                /* so volta com um novo ENTER */
if (active && channel < CHANNELS && (channelMask & (1u << channel)) != 0u)
{
    *duty = channelDuty[channel];
    controlled = true;
}
taskEXIT_CRITICAL();
```

- Sem comando por 1 s, as saídas voltam para a CAN.
- Com rotação do motor recebida há menos de 2 s, o teste é recusado. **Sem CAN, a PDM não sabe se o motor
  está ligado e aceita.**
- Só os canais 2 a 5 são aceitos. Servos, ESC e relé ficam de fora.

### Versão do firmware

A PDM diz qual código está nela. O Pitwall pergunta ao conectar e mostra em **Ao vivo**, no quadro Placa. O
número fica em um arquivo só ([version.h](../Core/App/version.h)). Aumente antes de gravar em uma placa do
carro:

```c
#define PDM_VERSION_MAJOR 1u
#define PDM_VERSION_MINOR 0u
#define PDM_VERSION_PATCH 0u
```

O commit e a data são preenchidos na compilação pelo CMake, que cria o `pdm_build_info.h`. O CubeIDE não cria
esse arquivo, e o código compila do mesmo jeito ([version_link.c](../Core/App/Uart/version_link.c)):

```c
#if __has_include("pdm_build_info.h")
#include "pdm_build_info.h"
#else
#define PDM_BUILD_COMMIT   ""
#define PDM_BUILD_MODIFIED 0u
#define PDM_BUILD_DATE     __DATE__
#endif
```

| Situação | O que o Pitwall mostra |
| --- | --- |
| Compilado de um commit limpo | `1.0.0`, `607065f`, data |
| Com mudanças em `Core/` ou no `.ioc` fora do commit | `607065f + mudanças sem commit` |
| Compilado no CubeIDE | `sem commit` |
| Firmware de teste | `1.0.0 (teste, corrente simulada)` |
| Firmware anterior ao comando `0x18` | `sem identificação` |

- O `CMakeLists.txt` e a pasta `cmake/` ficam só no PC do Diogo, fora do git. Em outro PC, o commit aparece como
  `sem commit`.
- No CubeIDE, a data é a da última vez que o `version_link.c` foi compilado. Para ter certeza dela, use
  Clean antes de Build.

## 8. Bootloader

```mermaid
flowchart TB
    R["Reset"] --> H["Saídas em pull-down, servos e ESC sem pulso"]
    H --> Q{"A aplicação pediu<br/>o bootloader?"}
    Q -->|sim| STAY["Fica no bootloader"]
    Q -->|não| V{"Metadados, vetores<br/>e CRC certos?"}
    V -->|não| STAY
    V -->|sim| W{"Chegou comando<br/>em 500 ms?"}
    W -->|sim| STAY
    W -->|não| J["Inicia a aplicação<br/>em 0x08010000"]
```

A aplicação pede o bootloader deixando uma marca em dois registradores do RTC, que sobrevivem ao reset
([boot_service.c](../Core/App/Uart/boot_service.c)). O bootloader lê e apaga a marca.

```c
RTC->BKP0R = BOOT_REQUEST_MARKER;
RTC->BKP1R = ~BOOT_REQUEST_MARKER;
```

**Atualização:**

```mermaid
sequenceDiagram
    participant P as AtualizarPDM
    participant A as Aplicação
    participant B as Bootloader
    P->>P: aviso de cuidado, pede confirmação
    P->>A: 0x06, ir para o bootloader
    A-->>P: certo, ou recusado se há saída ligada
    A->>B: marca no RTC e reset
    P->>B: 0x03, tamanho e CRC da imagem
    B->>B: apaga os metadados, depois a aplicação
    loop cada parte
        P->>B: 0x04, posição e dados
        B-->>P: até onde já gravou
    end
    P->>B: 0x05, terminar
    B->>B: confere o CRC e grava os metadados
    P->>B: 0x06, reset
    B->>A: inicia a aplicação nova
```

Os metadados são apagados primeiro e gravados por último. Se o cabo soltar ou a energia cair no meio, a
imagem fica inválida e a placa espera um novo envio ([boot_update.c](../Bootloader/boot_update.c)):

```c
return ReadU32(metadata + 8) == METADATA_COMMIT_MAGIC &&
       ReadU32(metadata + 12) == BootCRC_Calculate(metadata, 8U) &&
       ValidSize(size) && ReadVectors(size, vectors) &&
       ReadImageCrc(size, &actual) && actual == expected;
```

## 9. Leitura das correntes

As saídas ligam todas no início de um período de 10 ms, e os ADCs são disparados pelos timers em pontos
fixos desse período ([adc_manager.c](../Core/App/Adc/adc_manager.c)).

| ADC | Lê | Quando |
| --- | --- | --- |
| ADC1 | SW5, SW6, sensores, 4 entradas livres, VDDA e temperatura do chip | 1 vez por período, aos 450 µs |
| ADC2 | SW1 a SW4 | A cada 250 µs |

No ADC2 só valem as amostras tiradas com a saída ligada e já estável. As tiradas com a saída desligada
servem para achar curto ao +12 V:

```c
if ((convStart >= ADC_SW_SETTLE_US) && (convEnd <= ccr))
    ph = SW_ON;
else if ((convStart >= ccr + ADC_SW_OFF_SETTLE_US) && (convEnd <= ADC_PWM_PERIOD_US))
    ph = SW_OFF;
else
    continue;   /* transicao: amostra nao vale */
```

O valor publicado é a mediana dos últimos 3 períodos, em **contagens do ADC (0 a 4095)**, não em ampères.
O seletor fica no canal 0 e visita os canais 1 a 3 da SW5 e da SW6, sem usar as SW1 a SW4 nessa hora. Regras e
testes: [CAN.md](CAN.md#a-troca-do-seletor). O canal 1, a tensão e a temperatura das SW1 a SW4 não são lidos e aparecem
como zero.

## 10. Como mudar as coisas

| Quero | Onde |
| --- | --- |
| Mudar a mensagem CAN ou a lógica de uma saída, inclusive das AlwaysOn | Pitwall, abas CAN Inputs e Outputs. Não precisa compilar |
| Mudar o pulso ou a frequência dos servos e do ESC | Pitwall, aba Outputs. Não precisa compilar |
| Mudar o padrão de fábrica | `pdm_config.c`. Uma configuração já gravada na placa continua valendo |
| Criar um campo novo na configuração | `pdm_config.h`, `PdmConfig_Check`, `CONFIG_VERSION` e o `electron/pdm/config.ts` do Pitwall |
| Criar um comando novo na UART | `uart_link.c` (`LinkTask`) e a tabela do `Uart/README.md` |
| Mudar o que a PDM envia pela CAN | `pdm_messages.c` e a tabela do `Docs/CAN.md` |
| Mudar o número da versão | `Core/App/version.h` |
| Mudar pino, timer ou sensor de uma saída | `driver_cfg.c` e `outputMap`, em `output_control.c` |

Testes no PC, sem a placa (Python e `gcc`):

```powershell
python Testes/test_output_logic.py
python Testes/test_servos.py
python Testes/test_telemetry.py
python Testes/Simulacao/simular.py
python Testes/Placa/test_can.py --virtual
python Bootloader/Tests/test_host.py
```

O primeiro testa a lógica das saídas, a sobrecorrente e a gravação da configuração, com queda de energia em cada
palavra. O `simular.py` roda o firmware de verdade contra motores, curtos e valores de ADC simulados.

## 11. O que foi testado e o que falta

Testado na placa, alimentada só pelo ST-Link, sem 12 V, sem cargas e com a CAN simulada:

- Atualização pela UART, inclusive com resets e corte de energia no meio.
- Telemetria sem pacote perdido, modo de teste e lista CAN.
- 20 gravações seguidas da configuração pelo Pitwall, cerca de 0,6 s cada. Ela continua depois de reset e
  de atualizar o firmware.
- AlwaysOn com condição: desligada até chegar o valor, liga e desliga nos limites, e continua assim depois de
  um reset. O valor foi escrito direto na memória, sem passar pela CAN.
- 4 gravações cortadas por reset: sempre ficou a anterior ou a nova, inteira.
- CAN iniciando sozinha até 0,4 s depois de o barramento ficar livre, em 4 de 4 vezes.

Versão do firmware, em 28/12/2026:

| Teste | Resultado |
| --- | --- |
| Bytes da resposta: data do CMake e do compilador, commit vazio e comprido | Certo |
| Compilação ARM normal, de teste e sem o `pdm_build_info.h`, como no CubeIDE | As três compilam |
| Pitwall novo com PDM simulada, que responde os bytes gerados pelo código C | `1.0.0`, `607065f + mudanças sem commit`, `28/12/2026` |
| Placa de bancada com o firmware `34b96a1`: comando `0x18` | 10 de 10 respostas certas |
| A mesma placa: bootloader e configuração | Iguais, comparados na Flash antes e depois |
| A mesma placa: telemetria por 15 s | 151 pacotes, 0 perdidos, 0 com erro |
| Pitwall novo e Pitwall 0.2.0 com esse firmware | 57 pacotes cada, 0 perdidos. Só o novo mostra a versão |
| Pitwall novo com a placa de bancada, ainda com o firmware antigo | `sem identificação`, 59 pacotes, 0 perdidos |

Ainda falta:

- [ ] Desligar e ligar a energia de verdade com uma configuração gravada.
- [ ] Placa oficial com 12 V, cargas e a CAN do carro.
- [ ] Conferir no carro o byte dos CAN outputs: o código antigo lia o byte 1 da 1572, e o novo lê o byte 2.
- [ ] Medir o uso do processador com a CAN do carro.
- [ ] Converter as correntes para ampères. Faltam os valores de RSENSE.
- [ ] **Proteção de sobrecorrente: só avisa até a calibração.** Os quatro pinos foram conferidos na bancada em 28/12/2026 ([SOBRECORRENTE.md](SOBRECORRENTE.md), seção 6). Na placa de bancada, em 29/12/2026, falta o resistor ao GND da U5 (SW2). Falta conferir os RSENSE na placa oficial e acertar os limites com carga.
- [ ] Resistor de pull-down no PC12: solto, o relé do alternador vai para nível alto.
- [ ] Decidir sobre a detecção de queda de tensão (BOR) e a proteção de escrita do bootloader.
