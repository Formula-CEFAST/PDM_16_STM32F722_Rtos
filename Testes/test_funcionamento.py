"""Saídas, servos e tarefas na placa virtual, com a CAN falsa, em cada frequência dos servos. Sem placa.

Uso: python Testes/test_funcionamento.py [minutos simulados por frequência, 5 de fábrica]
"""

import random
import sys

import test_servos as servos               # também põe as pastas Placa e Simulacao no caminho
import test_can as can                     # noqa: E402
import test_sobrecorrente as base          # noqa: E402
from placa_virtual import VirtualBoard     # noqa: E402

ALWAYS_ON = ("PA8", "PA9", "PA10", "PB13", "PC11", "PC9")
BYTE_1553 = {"PC7": 2, "PC6": 3, "PB14": 4, "PC8": 5}
BIT_1572 = {"PC7": 2, "PC6": 3, "PB14": 4, "PC8": 5}


class Checker:
    def __init__(self):
        self.port = VirtualBoard()
        base.time = self.port
        self.board = can.CanBoard(self.port)
        self.timer = {n: servos.Timer.in_dll(self.port.firmware, n) for n in ("fakeTim2", "fakeTim3", "fakeTim4")}

    def command(self, duty=None, logic=(), servo=0, esc=0, relay=False):
        frame = bytearray(8)
        frame[0], frame[1] = servo, esc
        for pin, percent in (duty or {}).items():
            frame[BYTE_1553[pin]] = percent
        self.board.send_can(1553, frame)
        self.board.send_can(1572, bytes([0, 0, sum(1 << BIT_1572[p] for p in logic), 0, 0, 0, 0, 0]))
        self.board.send_can(1574, bytes([0, 0, 0, 0, 0, 50 if relay else 0, 0, 0]))

    def check(self, duty, servo, esc, relay):
        t = self.board.fresh()
        for pin in base.PINS:
            want = duty.get(pin, 0)
            assert abs(t.pwm[pin] - want) <= 1, f"{pin}: {t.pwm[pin]}%, pedido {want}%"
        assert t.pins["BUCK_2 PB12"] == (duty.get("PB14", 0) > 0)
        assert t.pins["Alternador PC12"] == relay
        assert all(t.pins[p] for p in ALWAYS_ON), t.pins
        tim2, tim4 = self.timer["fakeTim2"], self.timer["fakeTim4"]
        assert tim2.CCR3 == tim2.CCR4 == 2120 - 720 * servo // 100 or abs(tim2.CCR4 - (2120 - 7.2 * servo)) <= 1
        assert tim4.CCR2 == tim4.CCR3 == tim4.CCR4 == 1000 + 10 * esc

    def tasks_alive(self):
        reply = self.board.request(can.HEARTBEAT, b"", 0.5, 9)
        assert reply[1:3] == b"\0\0", f"tarefa parada {reply[1]:03b}, já pararam {reply[2]:03b}"


def main():
    minutes = float(sys.argv[1]) if len(sys.argv) > 1 else 5
    c = Checker()
    random.seed(1)
    c.board.run(1.2)
    factory = c.board.read_config()
    for ms in (20, 10, 5):
        c.command()
        c.board.run(1.5)
        c.board.write_config(servos.with_servos(factory, (ms, ms), [(2120, 1400)] * 2 + [(1000, 2000)] * 3))
        for pin in base.PINS:                          # uma de cada vez, pelo duty e pela lógica
            for percent in (10, 50, 100):
                c.command({pin: percent})
                c.check({pin: percent}, 0, 0, False)
            c.command(logic=[pin])
            c.board.run(1.2)                           # a rampa do soft start
            c.check({pin: 100}, 0, 0, False)
        steps, end = 0, c.port.monotonic() + minutes * 60
        while c.port.monotonic() < end:                # tudo junto, com valores sorteados
            duty = {pin: random.choice((0, 10, 35, 50, 80, 100)) for pin in base.PINS}
            servo, esc, relay = random.randint(0, 100), random.randint(0, 100), random.random() < 0.5
            c.command(duty, servo=servo, esc=esc, relay=relay)
            c.check(duty, servo, esc, relay)
            steps += 1
        c.tasks_alive()
        print(f"ok  servos a {1000 // ms} Hz: 4 saídas, relé, 6 AlwaysOn e 5 sinais certos em {steps} comandos, "
              f"{minutes:g} min simulados, nenhuma tarefa parada")


if __name__ == "__main__":
    main()
