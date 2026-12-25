# Bootloader UART da PDM F722

Atualiza a aplicação da PDM pela UART4, sem ST-Link. O protocolo e o código de recepção vêm do
bootloader da PDM G4.

- **Ligação:** UART4 a 115200 8N1. TX no PA0 (pino 14), RX no PA1 (pino 15) e GND comum.
  Com a ponte da Nucleo F767ZI: PC10 no pino 15 e PC11 no pino 14.
- **BOOT0 (pino 60):** precisa de pull-down (15 kΩ na placa de bancada). Solto, ele ficou em nível
  alto e a placa entrou no bootloader de fábrica da ST.

## Atualizar a aplicação

Desconecte as cargas ou desligue as saídas. Na pasta do projeto, com Python e `pyserial`:

```powershell
python Bootloader/Host/pdm_update.py COM4 update build/Debug/PDM_16_F72_Rtos.bin
```

O programa mostra os cuidados e só continua se você digitar SIM (`--sim` pula a pergunta, para testes
automáticos). Depois ele pede à aplicação para ir ao bootloader, apaga, grava, confere o CRC e reinicia.
Se o envio parar no meio, repita o comando: a imagem incompleta não é iniciada.

Com janela, em vez de linha de comando: `python Bootloader/Host/pdm_update_gui.py`. Para gerar um
`.exe` que não precisa de Python instalado:

```powershell
pip install pyserial pyinstaller
pyinstaller --onefile --windowed --name AtualizarPDM --distpath build/tools --workpath build/pyinstaller --specpath build Bootloader/Host/pdm_update_gui.py
```

| Situação | O que fazer |
| --- | --- |
| "há saída ligada" | Desligue as saídas. Comando de servo, ESC ou CAN diferente de zero também conta. As AlwaysOn não contam. |
| A aplicação não responde | Use `--aguardar-reset` antes de `update` e aperte o reset da placa. |
| Só consultar o bootloader | `... COM4 --aguardar-reset info` e aperte o reset. |
| Ir para o bootloader ou sair dele | `... COM4 reset boot` ou `... COM4 reset app` |

## Partida

1. As saídas ficam em pull-down e sem pulso (servos e ESC também).
2. O bootloader confere metadados, vetores e CRC da aplicação (cerca de 0,2 s para 48 KB).
3. Se estiver tudo certo, espera 500 ms por um comando e inicia a aplicação.
4. Se a imagem for inválida, ou se houver pedido da aplicação, continua no bootloader.

Qualquer comando válido na janela de 500 ms segura o bootloader até o próximo reset.

## Mapa da flash

| Setores | Endereço | Uso |
| --- | --- | --- |
| 0 e 1 | `0x08000000`, 32 KB | Bootloader |
| 2 | `0x08008000`, 16 KB | Configuração da PDM, gravada pela aplicação |
| 3 | `0x0800C000`, 16 KB | Metadados: tamanho, CRC da imagem, assinatura, CRC do registro |
| 4 a 7 | `0x08010000`, 448 KB | Aplicação |

O bootloader só consegue apagar e gravar os setores 3 a 7. Os metadados são apagados primeiro e
gravados por último. O CRC detecta erro, mas não prova quem fez o firmware.

A aplicação reserva os registradores `BKP0R` e `BKP1R` do RTC para o pedido de entrar no bootloader.

## Compilar e instalar o bootloader

Só é preciso na primeira vez, ou quando o bootloader mudar. `$probe` é o número de série do ST-Link.

```powershell
cmake -S Bootloader -B Bootloader/build -G Ninja
cmake --build Bootloader/build
STM32_Programmer_CLI -c port=SWD "sn=$probe" mode=UR -w Bootloader/build/PdmBoot_F722.elf -v
STM32_Programmer_CLI -c port=SWD "sn=$probe" mode=UR -hardRst
```

Não use apagamento geral. Depois, envie a aplicação pela UART.

**Gravar a aplicação pelo CubeIDE ou VS Code** não atualiza os metadados. A placa fica no bootloader
até receber a aplicação pela UART.

## Testes no PC

```powershell
gcc -std=c11 -Wall -Wextra -Werror -IBootloader -ICore/App/BootProtocol Bootloader/Tests/test_update.c Bootloader/boot_update.c Core/App/BootProtocol/boot_frame.c Core/App/BootProtocol/boot_crc.c -o build/test_boot.exe
build/test_boot.exe
python Bootloader/Tests/test_host.py
```

## O que foi medido na bancada (24/12/2026)

Placa alimentada só pelo ST-Link (3,25 V), sem 12 V e sem cargas.

- Atualização completa de 51 KB em 7,5 s, com um comando.
- 11 resets durante o envio (ao apagar, ao gravar e na conferência final) e 1 corte de energia no
  meio da gravação: em todos a placa ficou no bootloader e aceitou um novo envio.
- Recusa com saída acionada: 6 de 6. Ida ao bootloader e volta: 12 de 12.
- Na troca entre aplicação e bootloader, BUCK_2 (PB12) e relé do alternador (PC12) não apareceram em
  nível alto. A leitura foi a cada 4 ms, então um pulso mais curto não seria visto.

### Pinos soltos

Entre ligar a placa e o bootloader configurar os pinos, e enquanto o reset estiver pressionado,
as saídas ficam soltas. Soltei os 20 pinos de saída e li o nível:

- 18 vão para nível baixo.
- **PC12 (relé do alternador) vai sozinho para nível alto**, em menos de 0,15 s. Com o pull-down
  interno, ele fica em baixo. Recomendado: resistor externo de PC12 para GND.
- PC11 (AlwaysOn) também sobe quando todos estão soltos. Solto sozinho, fica em baixo.

### Ainda não verificado

- Pinos soltos com 12 V, na placa oficial.
- Corte de energia no instante em que os metadados são gravados (coberto só pelo teste no PC).
- Detecção de queda de tensão (BOR) desligada e setores 0 e 1 sem proteção contra gravação.
  Os dois ficam nos option bytes e não foram alterados.
