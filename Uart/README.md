# Telemetria da PDM F722 pela UART

A PDM envia correntes, estado das saídas e tensões pela UART4 (pinos 14 e 15), a 115200 8N1.
Usa o mesmo cabo e o mesmo quadro do [bootloader](../Bootloader/README.md). Só lê: não liga
nem desliga saída nenhuma.

O código da PDM fica em `Core/App/Uart/`, porque o CubeIDE só compila o que está em `Core`.

| Arquivo | O que faz |
| --- | --- |
| `Core/App/Uart/uart_link.c` | Dono da UART4: recebe por DMA e envia por interrupção |
| `Core/App/Uart/telemetry.c` | Junta os valores e envia na hora certa |
| `Core/App/Uart/telemetry_packet.c` | Formato do pacote, testado no PC |
| `Core/App/Uart/boot_service.c` | Pedido de entrar no bootloader |
| `Uart/Host/pdm_telemetry.py` | Leitor de exemplo no PC |

## Como funciona

1. O PC envia o comando `0x10`, sem dados. Repita a cada segundo.
2. A PDM responde com um quadro `0x90` na hora e depois a cada 100 ms.
3. Sem pedido novo por 3 s, a PDM para de enviar.
4. Um pedido de entrar no bootloader para a telemetria. Se for recusado, o próximo pedido a religa.

A sequência do quadro `0x90` sobe de 1 em 1: um salto mostra pacote perdido.

## Pacote, versão 1

87 bytes, little-endian, sem espaços entre os campos.

| Posição | Tipo | Campo |
| --- | --- | --- |
| 0 | u8 | Versão do pacote |
| 1 | u8 | Curto ao +12 V: bit 0 = SW1 até bit 3 = SW4 |
| 2 | u32 | Tempo ligada, em ms |
| 6 | u16 | VDDA, em mV |
| 8 | i16 | Temperatura do chip, em 0,1 °C |
| 10 | 8 × u16 | Corrente: SW1 canal 0, SW1 canal 1, até SW4 canal 1 |
| 26 | 4 × u16 | Tensão de SW1 a SW4 |
| 34 | 4 × u16 | Temperatura de SW1 a SW4 |
| 42 | 4 × u16 | SW5, canais 0 a 3 |
| 50 | 4 × u16 | SW6, canais 0 a 3 |
| 58 | u16 | Corrente dos sensores |
| 60 | 4 × u16 | Entradas analógicas livres 1 a 4, em mV |
| 68 | 5 × u8 | Duty real em %: PB14, PB15, PC6, PC7, PC8 |
| 73 | u8 | Pinos ligados: bit 0 PB12, 1 PC12, 2 PA8, 3 PA9, 4 PA10, 5 PB13, 6 PC11 |
| 74 | u8 | `canOutStatus`, um bit por saída |
| 75 | 8 × u8 | `genericPWMDuty` |
| 83 | u16 | Leituras do ADC1 descartadas |
| 85 | u16 | Períodos do ADC2 perdidos |

Os valores das smart switches e dos sensores são **contagens do ADC (0 a 4095)**, não ampères.
Mudou o formato, mude `TELEMETRY_PACKET_VERSION` e a tabela.

## Usar e testar

Precisa de Python com `pyserial`. O teste também precisa de `gcc` para PC.

```powershell
python Uart/Host/pdm_telemetry.py COM4 --segundos 10
python Uart/Tests/test_telemetry.py
```
