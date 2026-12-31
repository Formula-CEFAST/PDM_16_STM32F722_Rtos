# PDM F722

Firmware da PDM do carro de Fórmula SAE da Formula CEFAST, no STM32F722 com FreeRTOS. Recebe comandos da
Megasquirt pela CAN, controla as saídas de potência, os servos e o ESC, e conversa com o PC pela UART.

| Documento | Para quê |
| --- | --- |
| [Docs/ARQUITETURA.md](Docs/ARQUITETURA.md) | Entender como tudo funciona, com desenhos e trechos do código |
| [Docs/SOBRECORRENTE.md](Docs/SOBRECORRENTE.md) | A proteção de sobrecorrente: regras, ajustes, testes e resultados |
| [Docs/SERVOS.md](Docs/SERVOS.md) | Pulsos e frequência dos servos e do ESC, limites e testes |
| [Docs/CAN.md](Docs/CAN.md) | As mensagens que a PDM envia pela CAN, a tarefa vigia e o teste com loopback |
| [Bootloader/README.md](Bootloader/README.md) | Atualizar a placa pela UART |
| [Uart/README.md](Uart/README.md) | Formato dos comandos da UART |
| [Docs/GUIA_OUTRO_MODULO.md](Docs/GUIA_OUTRO_MODULO.md) | Levar a UART para outro módulo, como a MAQ. Também serve para passar a uma IA |

**A proteção de sobrecorrente ainda só avisa, sem cortar nada.** O que falta testar está no fim da arquitetura.
