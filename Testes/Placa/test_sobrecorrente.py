"""Testa a proteção de sobrecorrente na placa, sem nenhum atuador, com corrente simulada pela serial.

Precisa do firmware de teste (PDM_CORRENTE_SIMULADA) e de pyserial. Deixe as cargas e os 12 V desligados.

Uso: python Testes/Placa/test_sobrecorrente.py COM4
O resultado sai em build/placa/: resultado.md, telemetria.csv e a cópia da configuração.
"""

import argparse
import csv
import struct
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Uart" / "Host"))
import pdm_telemetry as tel

OUTPUT_TEST, CONFIG_READ, CONFIG_WRITE, CONFIG_SAVE, PROTECTION, CURRENT_SIM = 0x11, 0x13, 0x14, 0x15, 0x16, 0x17
EXIT, ENTER, APPLY = 0, 1, 2
OFF, WARN, PROTECT = 0, 1, 2
REPEAT_S = 0.25                     # a PDM desiste do teste após 1 s sem comando
CONFIG_VERSION, CONFIG_SIZE, CHUNK = 4, 2340, 240
OUTPUTS_AT, OUTPUT_SIZE = 1280, 96  # posição em PdmConfig

PINS = ("PC7", "PC6", "PB14", "PC8")        # na ordem da PDM
CHANNEL = {"PC7": 2, "PC6": 3, "PB14": 4, "PC8": 5}
SENSE = {"PC8": 0, "PC6": 1, "PC7": 2, "PB14": 3}
FOREVER = "PC6"                             # bomba de combustível: nunca bloqueia

# Ajustes do teste: limite de 2000 contagens acima do zero.
ZERO, LIMIT = 100, 2000
START_MS, TRIP_MS, RETRY_MS, RETRIES = 300, 100, 500, 3
NORMAL, HIGH = 600, 3200


class Board:
    """Repete os comandos de teste e guarda a telemetria enquanto espera."""

    def __init__(self, port):
        self.port = port
        self.reader = tel.FrameReader()
        self.sequence = 0
        self.responses = {}
        self.latest = None
        self.history = []
        self.duty = {}
        self.counts = {}
        self.testing = False
        self.next_repeat = self.next_telemetry = 0.0

    def send(self, command, payload=b""):
        self.sequence = (self.sequence + 1) & 0xFFFF
        self.port.write(tel.make_frame(command, self.sequence, payload))
        return command, self.sequence

    def poll(self):
        now = time.monotonic()
        if now >= self.next_telemetry:
            self.send(tel.TELEMETRY)
            self.next_telemetry = now + 1
        if self.testing and now >= self.next_repeat:
            self.repeat()
        for command, sequence, payload in self.reader.feed(self.port.read(self.port.in_waiting or 1)):
            if command == tel.TELEMETRY | tel.RESPONSE:
                self.latest = tel.decode(payload)
                self.history.append(self.latest)
            else:
                self.responses[command & 0x7F, sequence] = payload
                if command & 0x7F in (OUTPUT_TEST, CURRENT_SIM) and payload[0] != 0:
                    raise RuntimeError(f"A PDM recusou o comando 0x{command & 0x7F:02X}: estado {payload[0]}")

    def repeat(self):
        payload = bytearray(10)
        payload[0] = APPLY
        for pin, percent in self.duty.items():
            payload[1] |= 1 << CHANNEL[pin]
            payload[2 + CHANNEL[pin]] = percent
        counts = [0xFFFF] * 4
        for pin, value in self.counts.items():
            counts[SENSE[pin]] = value
        self.send(CURRENT_SIM, struct.pack("<4H", *counts))
        self.send(OUTPUT_TEST, bytes(payload))
        self.next_repeat = time.monotonic() + REPEAT_S

    def request(self, command, payload=b"", timeout=1.0, retries=2):
        for _ in range(retries + 1):
            key = self.send(command, payload)
            end = time.monotonic() + timeout
            while time.monotonic() < end:
                self.poll()
                if key in self.responses:
                    return self.responses.pop(key)
        return None

    def run(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.poll()

    def set(self, duty=None, counts=None):
        self.duty = dict(duty if duty is not None else self.duty)
        self.counts = dict(counts if counts is not None else self.counts)
        self.repeat()

    def wait(self, condition, timeout):
        """Espera uma telemetria nova que atenda à condição. Devolve se ela veio."""
        end = time.monotonic() + timeout
        seen = len(self.history)
        while time.monotonic() < end:
            self.poll()
            for t in self.history[seen:]:
                if condition(t):
                    return True
            seen = len(self.history)
        return False

    def fresh(self):
        """Telemetria de depois do último comando."""
        self.run(0.25)
        return self.latest

    def read_config(self):
        image = b""
        while len(image) < CONFIG_SIZE:
            reply = self.request(CONFIG_READ, struct.pack("<H", len(image)), 0.5, 9)    # a serial pode perder quadros
            if reply is None:
                raise RuntimeError("A PDM não respondeu à leitura da configuração")
            status, version, size, crc = struct.unpack_from("<BBHI", reply)
            if (status, version, size) != (0, CONFIG_VERSION, CONFIG_SIZE):
                raise RuntimeError(f"Configuração na versão {version}, com {size} bytes: firmware errado")
            image += reply[8:]
        if zlib.crc32(image) != crc:
            raise RuntimeError("A configuração chegou com erro")
        return image

    def write_config(self, image):
        for at in range(0, CONFIG_SIZE, CHUNK):
            if self.request(CONFIG_WRITE, struct.pack("<H", at) + image[at:at + CHUNK]) != b"\0":
                raise RuntimeError("A PDM não aceitou a configuração")
        reply = self.request(CONFIG_SAVE, struct.pack("<BHI", CONFIG_VERSION, CONFIG_SIZE, zlib.crc32(image)), 4, 0)
        if reply is None or reply[0] != 0:
            raise RuntimeError(f"A PDM não gravou a configuração: {reply and list(reply)}. "
                               "Estado 9 quer dizer que há saída ligada")

    def start(self):
        if self.request(OUTPUT_TEST, bytes([ENTER]) + bytes(9)) != b"\0":
            raise RuntimeError("A PDM recusou o modo de teste. O motor está ligado?")
        self.testing = True
        self.set({pin: 0 for pin in PINS}, {pin: NORMAL for pin in PINS})

    def stop(self):
        self.testing = False
        self.duty, self.counts = {}, {}
        self.request(OUTPUT_TEST, bytes([EXIT]) + bytes(9))


def test_config(image, mode):
    """A mesma configuração, com ajustes rápidos de sobrecorrente nas quatro saídas."""
    image = bytearray(image)
    for i, pin in enumerate(PINS):
        at = OUTPUTS_AT + OUTPUT_SIZE * i
        struct.pack_into("<ffHHHH", image, at + 48, LIMIT * 0.01, 0.01, ZERO, RETRY_MS, START_MS, TRIP_MS)
        image[at + 67] = 0                                  # sem soft start: o tempo fica mais fácil de conferir
        image[at + 68] = 255 if pin == FOREVER else RETRIES
        image[at + 69] = mode
    return bytes(image)


class Report:
    def __init__(self):
        self.rows = []

    def add(self, test, expected, got, ok):
        self.rows.append((test, expected, got, ok))
        print(f"{'ok    ' if ok else 'FALHOU'}  {test}: {got}")

    def failed(self):
        return sum(not row[3] for row in self.rows)

    def write(self, path):
        lines = ["| Teste | Esperado | Medido | Resultado |", "| --- | --- | --- | --- |"]
        lines += [f"| {t} | {e} | {g} | {'ok' if ok else '**falhou**'} |" for t, e, g, ok in self.rows]
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def all_pins(value):
    return {pin: value for pin in PINS}


def restart(board, duty):
    """Desliga por mais de 1 s, o que rearma tudo, limpa o histórico e liga com corrente normal."""
    board.set(all_pins(0), all_pins(NORMAL))
    board.run(1.3)
    board.request(PROTECTION, bytes([1, 0x0F]))
    board.set(duty)
    board.run((START_MS + 300) / 1000)


def is_on(t, pin):
    return t.pwm[pin] > 0 and (pin != "PB14" or t.pins["BUCK_2 PB12"])


def is_off(t, pin):
    return t.pwm[pin] == 0 and (pin != "PB14" or not t.pins["BUCK_2 PB12"])


def each_output_alone(board, report):
    for percent in (50, 100, 10):
        for bad in PINS:
            restart(board, {**all_pins(30), bad: percent})
            before = board.fresh()
            board.set(counts={**all_pins(NORMAL), bad: HIGH})
            cut = board.wait(lambda t: t.protection[bad].state == "cortada" and is_off(t, bad), 1)
            t = board.latest
            others = all(is_on(t, p) and t.protection[p].trips == 0 for p in PINS if p != bad)
            over = t.protection[bad].longest_ms
            board.set(counts=all_pins(NORMAL))
            back = board.wait(lambda t: t.protection[bad].state == "normal" and t.pwm[bad] == before.pwm[bad], 2)
            report.add(f"Corrente alta só na {bad}, a {percent}%",
                       f"só ela corta em {TRIP_MS} a {TRIP_MS + 20} ms, e religa quando a corrente baixa",
                       f"{'cortou' if cut else 'não cortou'} com {over} ms acima do limite, "
                       f"outras {'ligadas' if others else 'AFETADAS'}, {'religou' if back else 'não religou'}",
                       all(is_on(before, p) for p in PINS) and cut and others and back
                       and TRIP_MS <= over <= TRIP_MS + 20)


def block_and_rearm(board, report):
    limited = [pin for pin in PINS if pin != FOREVER]

    def block():
        board.set(counts=all_pins(HIGH))
        return board.wait(lambda t: all(t.protection[p].state == "bloqueada" for p in limited), 8)

    restart(board, all_pins(50))
    blocked = block()
    board.run(2)
    t = board.fresh()
    report.add("Corrente alta sem parar em todas", f"{RETRIES} tentativas e bloqueia, menos a {FOREVER}",
               ", ".join(f"{p} {t.protection[p].state} com {t.protection[p].trips} cortes" for p in PINS),
               blocked and all(t.protection[p].trips == RETRIES + 1 and is_off(t, p) for p in limited)
               and t.protection[FOREVER].state != "bloqueada" and t.protection[FOREVER].trips > RETRIES + 1)

    board.set(all_pins(0), all_pins(NORMAL))
    board.run(0.4)
    board.set(all_pins(50))
    t = board.fresh()
    report.add("Comando desligado por 0,4 s", "continua bloqueada",
               ", ".join(f"{p} {t.protection[p].state}" for p in limited),
               all(t.protection[p].state == "bloqueada" and is_off(t, p) for p in limited))

    board.set(all_pins(0))
    board.run(1.3)
    board.set(all_pins(50))
    t = board.fresh()
    report.add("Comando desligado por 1,3 s", "rearma e liga",
               ", ".join(f"{p} {t.protection[p].state}, {t.pwm[p]}%" for p in limited),
               all(t.protection[p].state == "normal" and is_on(t, p) for p in limited))

    blocked = block()
    board.set(counts=all_pins(NORMAL))
    board.request(PROTECTION, bytes([0, 1 << PINS.index("PC7")]))
    t = board.fresh()
    report.add("Rearmar só a PC7 pela serial", "PC7 liga, PB14 e PC8 continuam bloqueadas",
               ", ".join(f"{p} {t.protection[p].state}, {t.pwm[p]}%" for p in limited),
               blocked and is_on(t, "PC7") and all(t.protection[p].state == "bloqueada" for p in ("PB14", "PC8")))


def adc_values(board, report):
    top = ZERO + LIMIT
    for value in (0, 500, 1500, top - 20, top + 20, 3000, 4095):
        restart(board, all_pins(50))
        board.set(counts=all_pins(value))
        board.run(0.35)
        t = board.fresh()
        tripped = [p for p in PINS if t.protection[p].trips]
        expected = list(PINS) if value > top else []
        report.add(f"ADC em {value} contagens nas quatro", "corta" if expected else "não corta",
                   f"cortou {', '.join(tripped)}" if tripped else "não cortou", tripped == expected)


def short_peaks(board, report):
    board.set(all_pins(0), all_pins(HIGH))
    board.run(1.3)
    board.request(PROTECTION, bytes([1, 0x0F]))
    board.set(all_pins(50))
    board.run(START_MS / 1000 - 0.1)
    board.set(counts=all_pins(NORMAL))
    board.run(0.5)
    t = board.fresh()
    over = [t.protection[p].longest_ms for p in PINS]
    report.add(f"Partida com corrente alta por cerca de {START_MS - 100} ms", f"não corta, a partida tolera {START_MS} ms",
               f"{sum(t.protection[p].trips for p in PINS)} cortes, {min(over)} a {max(over)} ms acima do limite",
               all(t.protection[p].trips == 0 and is_on(t, p) for p in PINS) and min(over) >= 100)

    restart(board, all_pins(50))
    board.set(counts=all_pins(HIGH))
    board.run(0.05)
    board.set(counts=all_pins(NORMAL))
    board.run(0.3)
    t = board.fresh()
    over = [t.protection[p].longest_ms for p in PINS]
    report.add("Pico de cerca de 50 ms com a saída já ligada", f"não corta, o limite é {TRIP_MS} ms",
               f"{sum(t.protection[p].trips for p in PINS)} cortes, {min(over)} a {max(over)} ms acima do limite",
               all(t.protection[p].trips == 0 and is_on(t, p) for p in PINS) and min(over) > 0)


def warn_only(board, report):
    restart(board, all_pins(50))
    first = len(board.history)
    board.set(counts=all_pins(HIGH))
    board.run(2)
    t = board.fresh()
    always_on = all(is_on(x, p) for x in board.history[first:] for p in PINS)
    report.add("Modo só avisa, corrente alta por 2 s", "avisa e não desliga nada",
               ", ".join(f"{p} {t.protection[p].state}" for p in PINS) + (", todas ligadas" if always_on else ", DESLIGOU"),
               always_on and all(t.protection[p].state == "aviso" and t.protection[p].trips == 1 for p in PINS))


def save_history(board, path):
    with path.open("w", newline="", encoding="ascii") as f:
        out = csv.writer(f)
        out.writerow(["ms"] + [f"{p}_{field}" for p in PINS for field in ("duty", "estado", "cortes", "acima_ms")])
        for t in board.history:
            out.writerow([t.uptime_ms] + [value for p in PINS for value in (
                t.pwm[p], t.protection[p].state, t.protection[p].trips, t.protection[p].longest_ms)])


def test(port, folder):
    folder.mkdir(parents=True, exist_ok=True)
    board = Board(port)
    report = Report()
    if not board.wait(lambda t: True, 3):
        raise RuntimeError("Sem telemetria. Confira a porta, os fios e se o firmware é o novo")
    if board.request(CURRENT_SIM, struct.pack("<4H", *[0xFFFF] * 4)) != b"\0":
        raise RuntimeError("Este não é o firmware de teste: ele não aceita corrente simulada")
    original = board.read_config()
    (folder / "configuracao_original.bin").write_bytes(original)
    try:
        board.write_config(test_config(original, PROTECT))
        board.start()
        each_output_alone(board, report)
        block_and_rearm(board, report)
        adc_values(board, report)
        short_peaks(board, report)
        restart(board, all_pins(0))
        board.stop()
        board.write_config(test_config(original, WARN))
        board.start()
        warn_only(board, report)
    finally:
        try:
            if board.testing:
                restart(board, all_pins(0))
        finally:
            board.stop()
            board.run(0.3)
            board.write_config(original)
    report.add("Configuração original de volta", "igual à do começo", "comparada byte a byte",
               board.read_config() == original)
    report.write(folder / "resultado.md")
    save_history(board, folder / "telemetria.csv")
    print(f"{len(report.rows)} testes, {report.failed()} falhas. Resultado em {folder}")
    return report.failed()


def main():
    import serial
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("porta")
    parser.add_argument("--sim", action="store_true", help="não pergunta antes de ligar as saídas")
    parser.add_argument("--restaurar", type=Path, metavar="BIN", help="só grava de volta uma configuração salva")
    args = parser.parse_args()
    if not args.sim and not args.restaurar and input("As saídas PC7, PC6, PB14, PB12 e PC8 vão ligar. 12 V desligados e nenhum atuador "
                              "conectado? Digite SIM: ").strip().upper() != "SIM":
        raise SystemExit("Cancelado.")
    try:
        with serial.Serial(args.porta, 115200, timeout=0.01, write_timeout=1) as port:
            if args.restaurar:
                Board(port).write_config(args.restaurar.read_bytes())
                print("Configuração gravada.")
                return 0
            return test(port, ROOT / "build" / "placa")
    except (OSError, RuntimeError, ValueError) as error:
        raise SystemExit(f"{args.porta}: {error}") from error


if __name__ == "__main__":
    sys.exit(main())
