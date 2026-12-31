"""Grava pulsos e frequências na placa virtual, pela mesma serial do Pitwall, e confere os timers.

Uso: python Testes/test_servos.py
"""

import ctypes
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE / "Placa"), str(HERE / "Simulacao")]

import test_sobrecorrente as base          # noqa: E402
from placa_virtual import VirtualBoard     # noqa: E402

PWM_PERIOD = 10_000                        # us, das saídas de potência
ADC1_WINDOW = (430, 646)                   # us, tim.h
SERVO_START = 1000                         # us depois das saídas
TAIL = base.CONFIG_SIZE - 24               # servo_input, esc_input, os dois períodos e os 5 pulsos
SERVOS = {"servo 1 PB11": ("fakeTim2", 4), "servo 2 PB10": ("fakeTim2", 3), "PWM 1 PB9": ("fakeTim4", 4),
          "PWM 2 PB7": ("fakeTim4", 2), "PWM 5 PB8": ("fakeTim4", 3)}


class Timer(ctypes.Structure):
    _fields_ = [(name, ctypes.c_uint32) for name in ("CR1", "EGR", "ARR", "CNT", "CCR1", "CCR2", "CCR3", "CCR4")]


def with_servos(image, periods, pulses):
    image = bytearray(image)
    image[TAIL + 2:TAIL + 4] = bytes(periods)
    struct.pack_into("<10H", image, TAIL + 4, *(us for pair in pulses for us in pair))
    return bytes(image)


def edges_in_window(period, pulse):
    """Bordas do pulso que caem na leitura do ADC1, em 60 ms."""
    edges = [t + d for t in range(SERVO_START, SERVO_START + 60_000, period) for d in (0, pulse)]
    return sum(ADC1_WINDOW[0] <= t % PWM_PERIOD <= ADC1_WINDOW[1] for t in edges)


def main():
    port = VirtualBoard()
    base.time = port                       # o script segue o relógio da placa virtual
    board = base.Board(port)
    timer = {name: Timer.in_dll(port.firmware, name) for name in ("fakeTim2", "fakeTim3", "fakeTim4")}

    def pulse(name):
        which, channel = SERVOS[name]
        return getattr(timer[which], f"CCR{channel}")

    factory = board.read_config()
    board.run(0.05)
    assert [pulse(n) for n in SERVOS] == [2120, 2120, 1000, 1000, 1000]
    assert (timer["fakeTim2"].ARR, timer["fakeTim4"].ARR) == (19_999, 19_999)

    pulses = [(1000, 2000), (2300, 700), (1100, 1900), (1050, 2050), (500, 2500)]
    for periods in [(5, 20), (10, 5), (20, 10), (20, 20)]:
        timer["fakeTim3"].CNT = 4321       # dentro do trecho sem pulso
        image = with_servos(factory, periods, pulses)
        board.write_config(image)
        assert board.read_config() == image
        for which, ms in zip(("fakeTim2", "fakeTim4"), periods):
            t = timer[which]
            assert t.ARR == ms * 1000 - 1
            assert (4321 - t.CNT) % (ms * 1000) == SERVO_START, "o pulso saiu do lugar"
        board.run(0.05)
        assert [pulse(n) for n in SERVOS] == [first for first, _ in pulses]
        print(f"ok  servos a {1000 // periods[0]} Hz e PWM 1, 2 e 5 a {1000 // periods[1]} Hz")

    for bad in (with_servos(factory, (3, 20), pulses), with_servos(factory, (20, 20), [(499, 2000)] + pulses[1:])):
        try:
            board.write_config(bad)
        except RuntimeError as error:
            assert "[2, 44]" in str(error)
        else:
            raise AssertionError("aceitou uma configuração inválida")
    assert board.read_config() == image
    print("ok  333 Hz e pulso de 499 us recusados, e a configuração anterior continuou")

    for ms in (20, 10, 5):
        assert not any(edges_in_window(ms * 1000, us) for us in range(500, 2501))
    print("ok  50, 100 e 200 Hz: nenhuma borda na leitura do ADC1, com pulsos de 500 a 2500 us")
    hits = [us for us in range(500, 2501) if edges_in_window(3000, us)]
    ranges = [f"{us} a {next(e for e in hits if e >= us and e + 1 not in hits)}" for us in hits if us - 1 not in hits]
    print(f"    por isso 333 Hz ficou de fora: caem na leitura os pulsos de {', '.join(ranges)} us")


if __name__ == "__main__":
    main()
