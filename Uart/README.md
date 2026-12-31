# Telemetria da PDM F722 pela UART

A PDM envia correntes, estado das saídas e tensões pela UART4 (pinos 14 e 15), a 115200 8N1.
Usa o mesmo cabo e o mesmo quadro do [bootloader](../Bootloader/README.md). O PC só
comanda saídas no modo de teste, descrito abaixo.

O código da PDM fica em `Core/App/Uart/`, porque o CubeIDE só compila o que está em `Core`.

| Arquivo | O que faz |
| --- | --- |
| `Core/App/Uart/uart_link.c` | Dono da UART4: recebe por DMA e envia por interrupção |
| `Core/App/Uart/telemetry.c` | Junta os valores e envia na hora certa |
| `Core/App/Uart/telemetry_packet.c` | Formato do pacote, testado no PC |
| `Core/App/Uart/output_test.c` | Modo de teste: o PC comanda algumas saídas |
| `Core/App/Uart/can_list.c` | Envia a lista de mensagens CAN |
| `Core/App/Uart/version_link.c` | Diz qual versão do firmware está na placa |
| `Core/App/Can/can_monitor.c` | Guarda a última mensagem CAN de cada ID |
| `Core/App/Uart/boot_service.c` | Pedido de entrar no bootloader |
| `Uart/Host/pdm_telemetry.py` | Leitor de exemplo no PC |

## Como funciona

1. O PC envia o comando `0x10`, sem dados. Repita a cada segundo.
2. A PDM responde com um quadro `0x90` na hora e depois a cada 100 ms.
3. Sem pedido novo por 3 s, a PDM para de enviar.
4. Um pedido de entrar no bootloader para a telemetria. Se for recusado, o próximo pedido a religa.

A sequência do quadro `0x90` sobe de 1 em 1: um salto mostra pacote perdido.

## Pacote, versão 2

119 bytes, little-endian, sem espaços entre os campos.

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
| 73 | u8 | Pinos ligados: bit 0 PB12, 1 PC12, 2 PA8, 3 PA9, 4 PA10, 5 PB13, 6 PC11, 7 PC9 |
| 74 | u8 | `canOutStatus`, um bit por saída |
| 75 | 8 × u8 | `genericPWMDuty` |
| 83 | u16 | Leituras do ADC1 descartadas |
| 85 | u16 | Períodos do ADC2 perdidos |
| 87 | 4 × 8 bytes | Sobrecorrente de PC7, PC6, PB14 e PC8, nessa ordem |

Cada bloco da sobrecorrente:

| Posição | Tipo | Campo |
| --- | --- | --- |
| 0 | u8 | Estado: 0 normal, 1 contando, 2 aviso, 3 cortada, 4 bloqueada. Bit 7: ligada sem leitura de corrente |
| 1 | u8 | Tentativas seguidas |
| 2 | u16 | Quantas vezes cortou, ou avisou no modo só avisa |
| 4 | u16 | Pico, em contagens do ADC |
| 6 | u16 | Maior tempo seguido acima do limite, em ms |

Os valores das smart switches e dos sensores são **contagens do ADC (0 a 4095)**, não ampères.
Mudou o formato, mude `TELEMETRY_PACKET_VERSION` e a tabela.

## Modo de teste das saídas

Comando `0x11`, com 10 bytes:

| Posição | Campo |
| --- | --- |
| 0 | Ação: 0 sai, 1 entra, 2 aplica |
| 1 | Canais que o PC comanda, um bit para cada. Zero ao entrar |
| 2 a 9 | Duty de cada canal, de 0 a 100 |

Só os canais 2 (PC7), 3 (PC6), 4 (PB14, com o PB12 junto) e 5 (PC8) são aceitos. Os canais fora
da máscara continuam seguindo a CAN. O soft start continua valendo.

A resposta `0x91` tem 1 byte: 0 aceito, 1 fora do modo de teste, 2 comando inválido, 3 motor ligado.

- Repita o comando a cada 250 ms. Após 1 s sem comando, a PDM sai do modo de teste e as saídas
  voltam para a CAN. Só um novo "entra" religa.
- A PDM recusa o modo com o motor ligado: rotação na mensagem 1520, bytes 6 e 7, recebida há menos
  de 2 s. Sem essa mensagem, ela entende que o motor está desligado.
- A sobrecorrente vale também neste modo, mas uma saída configurada para só avisar não é cortada.

## Qual mensagem CAN ativa cada saída

Fica em `Core/App/Config/pdm_config.c`, em duas tabelas:

- `inputs`: valores lidos da CAN (ID, byte, tipo, escala).
- `outputs`: até 4 condições por saída, com E ou OU, e de qual valor vem o duty.

Se as condições forem verdadeiras, a saída usa o `on_duty`. Senão, usa o duty recebido. O
`output_logic.c` avalia as condições, e o `output_control.c` leva o resultado para `canOutStatus`
(lógica) e `genericPWMDuty` (duty). As AlwaysOn vão direto para o pino, e sem condição ficam ligadas. Se a
CAN parar, vale o último valor.

### Configuração gravada na Flash

O `pdm_config.c` é só o padrão. Ao ligar, a PDM usa a última configuração válida do setor 2 da Flash
(`config_store.c`). O setor guarda 6 gravações antes de ser apagado, então uma queda de energia durante
a gravação mantém a anterior. Se ela cair durante o apagamento, a PDM volta ao padrão. Atualizar o
firmware não mexe nesse setor.

Mudou um campo de `PdmConfig`? Aumente `CONFIG_VERSION`: as configurações já gravadas são ignoradas e a
PDM volta ao padrão, a não ser que você escreva a conversão, como `PdmConfig_FromV4`. Mude junto o `electron/pdm/config.ts` do Pitwall.

| Comando | Pedido | Resposta |
| --- | --- | --- |
| `0x13` ler | posição (u16) | estado, versão, tamanho (u16), CRC32 da configuração, até 240 bytes |
| `0x14` enviar parte | posição (u16), dados | estado. Fica só na RAM |
| `0x15` gravar | versão, tamanho (u16), CRC32 | estado, item errado (`CONFIG_CHECK_` em `pdm_config.h`) |

Estados: 0 = certo, 2 = inválido, 4 = erro na Flash, 5 = CRC errado, 9 = recusado porque há saída ligada.
Gravar para o processador por até 0,2 s, por isso a PDM só aceita com as saídas desligadas.

## Sobrecorrente

Comando `0x16`, com 2 bytes: a ação (0 rearma, 1 limpa pico, avisos e tempo) e as saídas (bit 0 PC7, 1 PC6,
2 PB14, 3 PC8). A resposta `0x96` tem 1 byte: 0 aceito, 2 comando inválido. O estado vem na telemetria.

Comando `0x17`, só no firmware de teste: contagens simuladas de SW1 a SW4 (4 × u16, `0xFFFF` = leitura de
verdade). Repita antes de 1 s. A resposta `0x97` tem 1 byte, com os mesmos estados. Veja
[SOBRECORRENTE.md](../Docs/SOBRECORRENTE.md).

## Versão do firmware

Comando `0x18`, sem dados. Só lê. A resposta `0x98` tem 27 bytes:

| Posição | Tipo | Campo |
| --- | --- | --- |
| 0 | u8 | Formato: 1 |
| 1 a 3 | 3 × u8 | Versão, como 1, 0, 0 |
| 4 | u8 | Bit 0: compilado com mudanças fora do commit. Bit 1: firmware de teste |
| 5 | 10 letras | Data da compilação, `2026-12-28` |
| 15 | 12 letras | Commit, completado com zeros. Tudo zero: sem commit |

Exemplo: `01 010000 01 323032362d31322d3238 363037303635660000000000` é a versão 1.0.0, com mudanças, de
2026-12-28, commit `607065f`.

Campo novo só entra no fim, para o Pitwall antigo continuar lendo. Um firmware anterior a este comando não
responde.

## Tarefa travada

Comando `0x19`, sem dados. Só lê. A resposta `0x99` tem 4 bytes:

| Posição | Campo |
| --- | --- |
| 0 | Formato: 1 |
| 1 | Tarefas paradas agora: bit 0 saídas, 1 servos, 2 leitura de corrente |
| 2 | Tarefas que já pararam desde que a PDM ligou |
| 3 | Mensagem 102 na CAN: 0 ainda não saiu, 1 saindo, 2 ninguém confirma |

O comando `0x1A` só existe no firmware de teste com loopback. Veja [CAN.md](../Docs/CAN.md).

## Lista de mensagens CAN

Comando `0x12`, com 1 byte: a posição inicial. A resposta `0x92` traz até 14 IDs. Repita com a
próxima posição até receber todos. A PDM guarda 32 IDs, na ordem em que chegaram.

Cabeçalho de 3 bytes: total de IDs, posição inicial, e 1 se algum ID não coube. Depois, por ID:

| Posição | Tipo | Campo |
| --- | --- | --- |
| 0 | u32 | ID. O bit 31 marca ID estendido |
| 4 | u8 | Tamanho dos dados |
| 5 | 8 × u8 | Dados |
| 13 | u16 | Quantas chegaram (volta a 0 depois de 65535) |
| 15 | u16 | Há quantos ms chegou a última (para em 65535) |

## Usar e testar

Precisa de Python com `pyserial`. O teste também precisa de `gcc` para PC.

```powershell
python Uart/Host/pdm_telemetry.py COM4 --segundos 10
python Testes/test_telemetry.py
python Testes/test_output_logic.py
python Testes/Simulacao/simular.py
```
