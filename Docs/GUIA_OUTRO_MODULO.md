# Levar a UART da PDM para outro módulo

Guia para fazer outra placa (MAQ, por exemplo) conversar com o Pitwall do mesmo jeito que a PDM: dados ao
vivo, configuração gravada na placa e atualização pela UART. Serve para uma pessoa ou para uma IA. Os
exemplos usam a MAQ, mas o nome pode ser qualquer um. Eles foram compilados e testados no PC, com a porta
serial simulada, e ainda não rodaram em uma placa.

| Repositório | Branch | O que tem |
| --- | --- | --- |
| [PDM_16_STM32F722_Rtos](https://github.com/Formula-CEFAST/PDM_16_STM32F722_Rtos) | `Config` | Firmware da PDM e bootloader |
| [Pitwall](https://github.com/Diogo-Pedrosa/Pitwall) | `pdm-ao-vivo` | Programa do PC, em `meu-app-config/` |

1. [Como funciona](#1-como-funciona)
2. [O que dá para aproveitar](#2-o-que-dá-para-aproveitar)
3. [Antes de começar](#3-antes-de-começar)
4. [Passo 1: a placa responde](#4-passo-1-a-placa-responde)
5. [Passo 2: o Pitwall pergunta](#5-passo-2-o-pitwall-pergunta)
6. [Passo 3: a tela](#6-passo-3-a-tela)
7. [Passo 4: configuração gravada na placa](#7-passo-4-configuração-gravada-na-placa)
8. [Passo 5: atualização pela UART](#8-passo-5-atualização-pela-uart)
9. [Problemas comuns](#9-problemas-comuns)
10. [Se você é uma IA](#10-se-você-é-uma-ia)

## 1. Como funciona

O PC pergunta e a placa responde. Toda mensagem, nos dois sentidos, tem o mesmo formato:

```text
AA 55 | versão (1) | comando (1) | sequência (2) | tamanho (2) | dados, até 256 | CRC32 (4)
```

- Os números vão com o byte menor primeiro (little-endian). A versão é sempre 1.
- A resposta usa o comando somado a `0x80` e repete a sequência do pedido.
- O CRC32 é o mesmo do ZIP e cobre tudo, menos o `AA 55` e o próprio CRC.
- A UART é 115200 8N1.

```mermaid
flowchart LR
    TELA["Tela do módulo"] <--> MAIN["main.ts e preload.ts"]
    MAIN <--> LINK["link.ts do módulo"]
    LINK <--> PROTO["protocol.ts"]
    PROTO <-->|UART| UL["uart_link.c"]
    UL <--> CMD["Um arquivo .c<br/>por comando"]
```

**Comandos já usados:**

| Comando | Uso |
| --- | --- |
| `0x01`, `0x03` a `0x06` | Bootloader. Não use para outra coisa |
| `0x10` a `0x15` | PDM |
| `0x20` em diante | Livres. Sugestão: uma faixa por módulo, como `0x20` a `0x2F` para a MAQ |

Com uma faixa para cada módulo, o Pitwall não confunde uma placa com outra.

## 2. O que dá para aproveitar

| Parte | Arquivos | O que fazer |
| --- | --- | --- |
| Formato das mensagens, STM | `Core/App/BootProtocol/` | Copiar sem mudar, exceto `boot_config.h` se usar o bootloader |
| Formato das mensagens, PC | `electron/pdm/protocol.ts` | Importar sem mudar |
| UART no STM | `Core/App/Uart/uart_link.c` e `.h` | Copiar, trocar a UART e a lista de comandos |
| Configuração na Flash | `Config/config_store.c`, `Config/config_flash.c`, `Uart/config_link.c` | Copiar, trocar a estrutura e o setor |
| Bootloader | `Bootloader/` | Copiar, trocar mapa da Flash, UART e pinos |
| Atualizador no PC | `Bootloader/Host/` | Copiar, trocar identificação, endereço e tamanho |
| Conexão no Pitwall | `electron/pdm/link.ts` | Usar o exemplo do passo 2. O da PDM mistura conexão e comandos dela |
| Dados, configuração e telas | `telemetry.ts`, `config.ts`, `pages/PDM*.tsx` | Fazer os do módulo, usando os da PDM como modelo |

## 3. Antes de começar

Tenha estas respostas. Sem elas, o código compila mas não funciona:

- [ ] Qual microcontrolador? Com FreeRTOS?
- [ ] Qual UART, em quais pinos? Ela já é usada por outra coisa?
- [ ] Qual canal de DMA está livre para receber?
- [ ] Quais valores o Pitwall precisa mostrar?
- [ ] O que precisa mudar sem recompilar?
- [ ] Há saídas que podem ligar algo perigoso? Quais pinos?

**O que muda conforme o microcontrolador:**

| Família | `uart_link.c` |
| --- | --- |
| STM32F7 | Serve quase direto: troque UART, pinos e DMA |
| STM32F4 | A UART usa os registradores `SR` e `DR` em vez de `ISR`, `ICR`, `RDR` e `TDR` |
| STM32G4, H7 e outros | Também muda a configuração do DMA. Refaça `StartReception` |
| Não é STM32 | Reescreva a UART. O formato da seção 1 continua valendo |

Sem FreeRTOS, chame o conteúdo do `for` da `LinkTask` no laço principal e troque os `osDelay`.

## 4. Passo 1: a placa responde

**1.** Configure a UART no CubeMX, a 115200 8N1, **sem** ligar a interrupção dela: o `uart_link.c` já tem o
handler.

**2.** Copie `BootProtocol/`, `uart_link.c` e `uart_link.h`.

**3.** No `uart_link.c`, troque:

| Na PDM | Troque por |
| --- | --- |
| `UART4`, `UART4_IRQn`, `UART4_IRQHandler` | A UART do módulo |
| `DMA1_Stream2`, `DMA_CHANNEL_4`, `DMA1->LIFCR` e os `CTCIF2`, `CHTIF2`... | O DMA de recepção dessa UART, na tabela do manual de referência |
| `GPIOA`, `PUPDR1` | O pino RX, para o pull-up |
| Os `#include` e os `else if` da PDM | Os do módulo |
| `Telemetry_Service()` | `portMAX_DELAY`, se a placa só responde quando perguntam |

**4.** Crie um arquivo por comando. Este responde o tempo ligada e a tensão da bateria:

```c
// maq_status.h
#ifndef MAQ_STATUS_H_
#define MAQ_STATUS_H_

#include "BootProtocol/boot_protocol.h"

#define MAQ_STATUS_COMMAND 0x20u       /* a resposta usa 0xA0 */
#define MAQ_STATUS_VERSION 1u          /* mude se o formato mudar */

void MaqStatus_OnRequest(const Boot_FrameView *request);

#endif
```

```c
// maq_status.c
#include "maq_status.h"
#include "uart_link.h"
#include "cmsis_os.h"
#include "main.h"

extern volatile uint16_t batteryMv;    /* troque pela variavel do modulo */

/* Resposta: versao (u8), tempo ligada em ms (u32), bateria em mV (u16). */
void MaqStatus_OnRequest(const Boot_FrameView *request)
{
    const uint32_t uptime = HAL_GetTick();
    const uint16_t battery = batteryMv;
    const uint8_t payload[7] = {
        MAQ_STATUS_VERSION,
        (uint8_t)uptime, (uint8_t)(uptime >> 8), (uint8_t)(uptime >> 16), (uint8_t)(uptime >> 24),
        (uint8_t)battery, (uint8_t)(battery >> 8),
    };

    while (UartLink_IsBusy())
        osDelay(1);
    (void)UartLink_Send(MAQ_STATUS_COMMAND | BOOT_PROTOCOL_RESPONSE_FLAG, request->sequence,
                        payload, sizeof(payload));
}
```

**5.** Na `LinkTask`, troque os comandos da PDM por este:

```c
if (request.command == MAQ_STATUS_COMMAND)
    MaqStatus_OnRequest(&request);
```

**6.** Chame `UartLink_Init()` depois de iniciar a UART e antes de iniciar o FreeRTOS. Na PDM fica em
`Core/Src/freertos.c`.

## 5. Passo 2: o Pitwall pergunta

Crie `electron/maq/link.ts`. Ele usa o `protocol.ts` da PDM e não mexe em nada dela:

```ts
import { SerialPort } from 'serialport';
import { encodeFrame, FrameReader, RESPONSE_FLAG } from '../pdm/protocol';

const STATUS_COMMAND = 0x20;
const STATUS_VERSION = 1;
const RESPONSE_MS = 300;

export interface MaqStatus { uptimeMs: number; batteryV: number }

export function decodeStatus(p: Buffer): MaqStatus {
  if (p.length !== 7 || p[0] !== STATUS_VERSION) throw new Error('A resposta não é da MAQ, ou é de outra versão.');
  return { uptimeMs: p.readUInt32LE(1), batteryV: p.readUInt16LE(5) / 1000 };
}

export class MaqLink {
  private port: SerialPort | null = null;
  private sequence = 0;
  private readonly waiting = new Map<string, (payload: Buffer | null) => void>();

  async connect(path: string) {
    await this.close();
    const port = new SerialPort({ path, baudRate: 115200, autoOpen: false });
    await new Promise<void>((resolve, reject) => port.open((error) => (error ? reject(error) : resolve())));
    const reader = new FrameReader();
    port.on('data', (data: Buffer) => {
      for (const frame of reader.feed(data)) {
        this.waiting.get(`${frame.command & ~RESPONSE_FLAG}:${frame.sequence}`)?.(frame.payload);
      }
    });
    port.on('error', () => {}); // o pedido sem resposta já avisa
    port.on('close', () => { if (this.port === port) this.port = null; });
    this.port = port;
  }

  async close() {
    const port = this.port;
    this.port = null;
    if (port?.isOpen) await new Promise<void>((resolve) => port.close(() => resolve()));
  }

  // null: a placa não respondeu.
  async readStatus(): Promise<MaqStatus | null> {
    const payload = await this.request(STATUS_COMMAND);
    return payload && decodeStatus(payload);
  }

  // Serve para qualquer comando novo.
  request(command: number, payload = Buffer.alloc(0)): Promise<Buffer | null> {
    if (!this.port) return Promise.resolve(null);
    const sequence = this.sequence;
    this.sequence = (sequence + 1) & 0xffff;
    const key = `${command}:${sequence}`;
    return new Promise((resolve) => {
      const finish = (response: Buffer | null) => {
        clearTimeout(timer);
        this.waiting.delete(key);
        resolve(response);
      };
      const timer = setTimeout(() => finish(null), RESPONSE_MS);
      this.waiting.set(key, finish);
      this.port!.write(encodeFrame(command, sequence, payload));
    });
  }
}
```

Depois, ligue à tela em três arquivos:

```ts
// electron/main.ts
import { MaqLink } from './maq/link';
const maqLink = new MaqLink();
ipcMain.handle('maq:connect', (_, portPath: string) => maqLink.connect(portPath));
ipcMain.handle('maq:readStatus', () => maqLink.readStatus());
ipcMain.handle('maq:disconnect', () => maqLink.close());

// electron/preload.ts, dentro de exposeInMainWorld('api', { ... })
connectMaq: (path: string) => ipcRenderer?.invoke('maq:connect', path),
readMaqStatus: () => ipcRenderer?.invoke('maq:readStatus'),
disconnectMaq: () => ipcRenderer?.invoke('maq:disconnect'),

// src/vite-env.d.ts, dentro de api
connectMaq: (path: string) => Promise<void>;
readMaqStatus: () => Promise<import('../electron/maq/link').MaqStatus | null>;
disconnectMaq: () => Promise<void>;
```

**Só um dono por porta COM.** No `cleanup` do `main.ts`, chame também `maqLink.close()`. Antes de conectar a
MAQ em uma porta, feche a PDM se ela estiver na mesma, como o `serial:open` já faz.

## 6. Passo 3: a tela

1. Crie `src/components/pages/MAQLive.tsx`. Leia `readMaqStatus()` a cada segundo com `setInterval` e limpe
   o intervalo ao sair.
2. Acrescente a rota em `src/main.tsx`.
3. Mostre quando a placa não responde. Valor antigo parecendo atual engana quem está no box.

Para o visual, use de modelo a `PDMLive.tsx` e a `PdmConnection.tsx`. As telas nunca montam bytes: isso fica
em `electron/`.

Se precisar de dados mais rápidos que um pedido por segundo, copie a ideia do `telemetry.c`: o PC pede uma vez
por segundo, a placa envia a cada 100 ms e para sozinha depois de 3 s sem pedido.

## 7. Passo 4: configuração gravada na placa

Faça só se o módulo precisar mudar algo sem recompilar.

| Arquivo da PDM | No módulo novo |
| --- | --- |
| `Config/pdm_config.h` e `.c` | Outra estrutura, o padrão dela e uma função que recusa valor errado |
| `Config/config_store.c` | Troque o nome da estrutura |
| `Config/config_flash.h` e `.c` | Troque o endereço e o setor. **Não pode ter programa nele** |
| `Uart/config_link.c` | Troque os números dos comandos e a checagem de saída ligada |
| `electron/pdm/config.ts` | Outro arquivo, com os mesmos campos na mesma ordem |

Regras que evitam defeito difícil de achar:

- A estrutura do C e o arquivo do Pitwall mudam juntos, e a versão aumenta nos dois.
- Mantenha o `_Static_assert` do tamanho. Ele acusa um campo novo esquecido.
- Gravar na Flash para o processador, até meio segundo ao apagar. Só aceite com as saídas desligadas.
- Em STM32 que grava 64 bits por vez (G4, L4), `config_flash.c` precisa ser refeito.

## 8. Passo 5: atualização pela UART

Faça por último, com o resto funcionando. Se o bootloader falhar, a placa só volta pelo ST-Link.

| Onde | O que trocar |
| --- | --- |
| `BootProtocol/boot_config.h` | Endereços, tamanho da Flash e da RAM, tabela de vetores e **`BOOT_TARGET_ID`** |
| `Bootloader/boot_flash.h` e `boot_flash_stm32f7.c` | Setores, e a gravação se não for F7 |
| `Bootloader/main.c` | Pinos das saídas que precisam ficar desligadas, e a UART |
| `Bootloader/boot_platform.c` | A UART e os pinos que voltam ao normal antes de iniciar a aplicação |
| `Bootloader/Host/pdm_update.py` | `TARGET_ID`, `APP_ADDRESS` e `CAPACITY` |
| Arquivo `.ld` da aplicação | Começo da Flash depois do bootloader |
| `main.c` da aplicação | O `SCB->VTOR`, como na PDM |
| `boot_service.c` | A checagem de saída ligada |

**Dê um `BOOT_TARGET_ID` diferente para cada módulo.** O atualizador confere esse número antes de enviar. É
ele que impede gravar o programa da PDM na MAQ.

## 9. Problemas comuns

| Sintoma | Onde olhar |
| --- | --- |
| Nada responde | TX e RX trocados, GND sem ligar, velocidade errada |
| Nada responde, mas a fiação está certa | `UartLink_Init()` não foi chamado, ou o DMA é de outra UART |
| Erro de `UART_IRQHandler` repetido ao compilar | A interrupção foi ligada no CubeMX. Desligue |
| Responde às vezes | Relógio da placa fora do valor, ou interrupção longa sem DMA na recepção |
| Primeiro comando funciona e o próximo trava | Um comando não respondeu, ou espera sem `osDelay` |
| "Está em uso por outro programa" | Outra tela, outro Pitwall ou um terminal está com a porta |
| Valores sem sentido | Ordem ou tamanho dos campos diferente entre o C e o TypeScript |

## 10. Se você é uma IA

Leia nesta ordem, antes de escrever código:

1. Este arquivo inteiro.
2. `Uart/README.md`, com o formato de cada comando da PDM.
3. `Core/App/Uart/uart_link.c` e `can_list.c`, o comando mais simples.
4. No Pitwall, `electron/pdm/protocol.ts` e `link.ts`.
5. O projeto do módulo novo: `.ioc`, `main.c` e o que já usa a UART e o DMA.

Regras:

- Pergunte o que faltar da seção 3. Não invente pino, UART, DMA nem o que cada saída liga.
- Não mude a PDM para encaixar o outro módulo. Copie ou importe.
- Faça um passo por vez e teste antes do próximo. O passo 1 sozinho já pode ser testado.
- Não grave na placa sem a pessoa autorizar, e avise antes de qualquer teste que ligue uma saída.
- Não use apagamento geral da Flash: ele apaga o bootloader.
- Diga o que foi testado na placa e o que só compilou.

**Pronto quando:**

- [ ] A placa responde ao comando novo por 1 minuto, sem perder resposta.
- [ ] O Pitwall avisa quando o cabo é desligado e volta quando ele é ligado.
- [ ] A PDM continua conectando, e `npm test` passa.
- [ ] Os comandos novos estão em uma tabela no README do módulo.
