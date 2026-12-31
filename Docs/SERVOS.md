# Servos e ESC

Os pulsos e a frequência dos cinco sinais são mudados pelo Pitwall, em **Outputs > Servos e ESC**, desde o firmware
1.3.0. Não precisa compilar.

| Situação | Data |
| --- | --- |
| Código e testes no PC | 31/12/2026 |
| Placa de bancada e servos de verdade | **Falta** |

## 1. Os sinais

| Sinal | Pino | Timer | Quem comanda, de fábrica | No carro, dito pelo Diogo em 31/12/2026 |
| --- | --- | --- | --- | --- |
| Servo 1 | PB11 | TIM2 CH4 | Generic PWM 1: 1553, byte 0 | Coletor |
| Servo 2 | PB10 | TIM2 CH3 | Generic PWM 1 | Coletor |
| PWM 1 | PB9 | TIM4 CH4 | Generic PWM 2: 1553, byte 1 | ESC da ventoinha, ou reserva sem uso |
| PWM 2 | PB7 | TIM4 CH2 | Generic PWM 2 | ESC da ventoinha, ou reserva sem uso |
| PWM 5 | PB8 | TIM4 CH3 | Generic PWM 2 | ESC da ventoinha, ou reserva sem uso |

Os servos do coletor são **Savöx SW-2294SG**, dito pelo Diogo em 31/12/2026. O ESC está em um dos três PWM. Os três
saem com o mesmo comando, e o Diogo decidiu em 31/12/2026 deixar assim por enquanto.

Para deixar só um seguindo o comando, sem mudar o firmware, grave 1000 µs em 0% e em 100% nos outros dois. Eles continuam
com um pulso, mas parado em 1000 µs.

A energia dos servos vem da PB14 e da PB12, que continuam em 100 Hz. Este documento trata só dos sinais.

## 2. O que dá para mudar

| Campo | Limites | De fábrica |
| --- | --- | --- |
| Pulso em 0% e em 100%, um par por sinal | 500 a 2500 µs | Servos 1 e 2: 2120 e 1400. PWM 1, 2 e 5: 1000 e 2000 |
| Frequência dos servos 1 e 2 | 50, 100 ou 200 Hz | 50 Hz |
| Frequência dos PWM 1, 2 e 5 | 50, 100 ou 200 Hz | 50 Hz |

Para inverter o sentido, o pulso em 0% fica maior que o de 100%, como já é nos servos do coletor.

- **O pulso em 0% é também o de quando a PDM liga**, até a primeira mensagem da CAN.
- **No ESC, o pulso em 0% precisa ser o de motor parado.** Se for maior, a ventoinha pode girar sozinha ao ligar.
- **Um pulso além do curso força o servo contra o batente** e pode danificá-lo. Mude aos poucos.
- Confira no manual do ESC se ele aceita mais de 50 Hz.

### O servo do coletor, Savöx SW-2294SG

Dados do [fabricante](https://www.teamsavox.com/product/sw-2294sg/) e da
[folha de dados](https://www.minicars.se/internt/artiklar/internal_documents/SW-2294SG_Spec-Sheet.pdf), lidos em
31/12/2026:

| Dado | Servo | Na PDM |
| --- | --- | --- |
| Frequência | 50 a 360 Hz | 50 Hz de fábrica. 100 e 200 Hz também servem |
| Pulso | 600 a 2400 µs, cerca de 180° | 2120 a 1400 µs, cerca de 72°. O Pitwall aceita de 500 a 2500: não passe do limite do servo |
| Tensão | 16,8 V, sem mínimo informado | 14 V no carro, já funcionando, dito pelo Diogo em 31/12/2026. O esquemático ainda mostra 7,2 V |
| Corrente travado | 5,2 A a 16,8 V | Dois servos: até 10,4 A. O limite de fábrica da PB14 é 20 A |

Os 72° saem da conta 720 µs × 180° / 1800 µs. Os valores de fábrica não mudaram por causa do modelo.

## 3. A conta

[output_logic.c](../Core/App/Saidas/output_logic.c):

```c
return (uint16_t)(from + (to - from) * (int32_t)percent / 100);
```

| Comando | Servos 1 e 2, de fábrica | Com 1000 e 2000 µs |
| --- | --- | --- |
| 0% | 2120 µs | 1000 µs |
| 50% | 1760 µs | 1500 µs |
| 100% | 1400 µs | 2000 µs |

O código antigo dizia 600 e 2200 µs para os servos 1 e 2, mas a conta dele só usava de 2120 a 1400. As pontas ficaram
iguais. No meio, a diferença é de até 16 µs, porque a conta antiga andava em passos de 16 µs.

## 4. Por que só 50, 100 e 200 Hz

O ADC1 lê de 430 a 646 µs em cada período de 10 ms, já com 20 µs de folga. Uma borda de pulso nesse trecho pode
estragar a leitura. Por isso o pulso dos servos começa 1000 µs depois das saídas:

```text
0        430-646      1000 ............ 1500 a 3500            10000 µs
saídas   ADC1 lê      pulso sobe        pulso desce            próximo período
```

Com períodos de 20, 10 e 5 ms, as bordas caem sempre nos mesmos lugares, e nenhuma entra na leitura. Em 333 Hz, entram
as dos pulsos de 500 a 646, de 1430 a 1646 e de 2430 a 2500 µs. O compilador confere a regra
([output_control.c](../Core/App/Saidas/output_control.c)):

```c
#if (SERVO_PHASE_US <= ADC1_WIN_END_US) || \
    ((SERVO_PHASE_US + CONFIG_PULSE_MAX_US) >= (SERVO_MIN_PERIOD_US + ADC1_WIN_START_US))
#error "SERVO_PHASE_US poe uma borda dos servos dentro da leitura do ADC1"
#endif
```

Para aceitar outra frequência, mude `PeriodIsValid`, em `pdm_config.c`, e a lista do Pitwall. Meça antes as leituras
descartadas do ADC1, na aba Ao vivo.

## 5. A troca de frequência

Ela acontece no **Gravar na PDM**, que já exige as saídas desligadas e o comando dos servos e do ESC em 0%. O firmware
espera um trecho sem pulso, menos de 10 ms, e então troca os dois timers:

```c
timer->ARR = period - 1u;
timer->CNT = (TIM3->CNT + period - SERVO_PHASE_US) % period;
```

Assim nenhum pulso é cortado ao meio, e os timers das saídas e do ADC não param.

Mudar o pulso em 0% move o servo assim que a configuração é gravada, se ele estiver com energia.

## 6. Configuração antiga

A versão da configuração passou de 4 para 5. As gravadas nas versões 3 e 4 continuam valendo e ganham os pulsos de
fábrica a 50 Hz. O Pitwall 0.3.0 não lê a versão 5: atualize os dois juntos.

Voltar a um firmware antigo ignora o que foi gravado na versão 5. Antes disso, use Salvar versão no Pitwall.

## 7. Testes no PC, 31/12/2026

```powershell
python Testes/test_output_logic.py
python Testes/test_servos.py
python Testes/test_funcionamento.py 60
python Testes/Simulacao/simular.py
```

| Teste | Resultado |
| --- | --- |
| Pulso de 0 a 100%, nos cinco sinais, contra a conta antiga | PWM 1, 2 e 5 iguais. Servos 1 e 2 iguais nas pontas e a no máximo 16 µs no meio |
| Sentido invertido, limites de 500 e 2500 µs, comando acima de 100% | Certo |
| Setor da Flash com 1 a 6 gravações da versão 4 e 1 a 7 da versão 3 | Vale a última, com os servos de fábrica |
| Queda de energia na primeira gravação nova | Vale a antiga. Com o setor cheio, volta ao padrão |
| Placa virtual: gravar pela serial 200, 100 e 50 Hz e pulsos diferentes nos cinco | Timers e pulsos certos, e o pulso começa sempre em 1000 µs |
| Placa virtual: 333 Hz e pulso de 499 µs | Recusados, e a configuração anterior continua |
| Pulsos de 500 a 2500 µs, de 1 em 1, a 50, 100 e 200 Hz | Nenhuma borda na leitura do ADC1 |
| Mensagens da CAN e tarefa vigia na placa virtual | 43 de 43 |
| Saídas PC7, PC6, PB14 com PB12, PC8, relé, 6 AlwaysOn e os 5 sinais, a 50, 100 e 200 Hz | Certos em 34.385 comandos sorteados |
| Travamento: 60 min simulados em cada frequência | Nenhuma tarefa parada |
| ADC1 e ADC2 com o `adc_manager.c` de verdade: SW1 a SW4, 4 canais da SW5 e 4 da SW6, sensores e 4 spares | Todos certos antes e depois de trocar a frequência, sem leitura descartada |
| Curto, motor travado e leituras falsas (`simular.py`) | Cortes certos. Falha 1 conferência, a contagem de casos sorteados da linha 776, igual na branch PC9 |
| `test_sobrecorrente.py` na placa virtual | 23 de 27. Os 4 casos a 10% de duty falham igual na PC9: o ADC da placa virtual não tem amostras nesse duty |

A placa virtual tem um relógio simples: ela não testa a espera pelo trecho sem pulso, nem interrupções,
prioridades do FreeRTOS ou a parte elétrica dos ADCs. Um travamento desse tipo só aparece na placa.

## 8. O que falta

- [ ] Medir pulso e frequência em cada pino da placa de bancada. Um multímetro com Hz e duty serve: a 50 Hz, 2120 µs
  dão 10,6%, e 1400 µs, 7,0%.
- [ ] Comparar as leituras descartadas do ADC1 a 50, 100 e 200 Hz.
- [ ] Trocar a frequência com um servo ligado e ver se ele se mexe.
- [x] Modelo dos servos: Savöx SW-2294SG.
- [ ] Modelo do ESC, para saber a frequência que ele aceita.
- [ ] Achar o curso de cada servo, primeiro solto e depois montado no coletor.
