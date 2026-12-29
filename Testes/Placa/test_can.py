"""Confere na placa, ou na placa virtual, as mensagens que a PDM envia pela CAN, sem outro módulo.

Precisa do firmware de teste (PDM_CORRENTE_SIMULADA e PDM_CAN_LOOPBACK): a CAN recebe o que ela mesma
envia. Deixe as cargas, os 12 V e os 7,2 V desligados.

Uso: python Testes/Placa/test_can.py --virtual
     python Testes/Placa/test_can.py COM4
O resultado sai em build/placa/can/resultado.md, com a cópia da configuração.
"""

import argparse
import struct
import sys
from pathlib import Path

import test_sobrecorrente as base
from test_sobrecorrente import HIGH, NORMAL, PINS, PROTECT, WARN, Board, Report, all_pins, restart, tel, test_config

CAN_LIST, VERSION, HEARTBEAT, CAN_TEST = 0x12, 0x18, 0x19, 0x1A
HOLD, SHORTS, SEND, CLEAR, READ = 0, 1, 2, 3, 4
STATUS_ID, CURRENTS_ID, BOARD_ID, ALWAYS_ON_ID = 102, 103, 105, 109
EXTENDED = 0x80000000
GENERAL = ("normal", "aviso", "cortada", "bloqueada", "tarefa parada")
ON_BIT = {"PC7": 0x01, "PC6": 0x02, "PB14": 0x14, "PC8": 0x08}      # a PB12 acompanha a PB14
RELAY_BIT = 0x40
# Na ordem da 109: pino, posição na configuração, smart switch e canal
ALWAYS_ON = (("PA8", 6, "sw6", 3), ("PA9", 7, "sw6", 1), ("PA10", 8, "sw6", 0), ("PB13", 5, "sw6", 2),
             ("PC11", 9, "sw5", 3), None, ("PC9", 10, "sw5", 1))      # None: sensores, sem calibração


def ms3(data, offset, size, multiply=1, divide=1, add=0, signed=False):
    """A conta da tela "CAN Receiving" da MS3. B1U = 1 byte, B2U = 2 bytes, B2S = com sinal, o mais alto primeiro."""
    return int.from_bytes(data[offset:offset + size], "big", signed=signed) * multiply / divide + add


class CanBoard(Board):
    def can_test(self, *payload):
        reply = self.request(CAN_TEST, bytes(payload), 0.5, 9)
        if reply is None or reply[0] != 0:
            raise RuntimeError("Este não é o firmware de teste com loopback, ou o comando falhou")
        return reply

    def messages(self):
        """ID -> (tamanho, dados, quantas chegaram, idade em ms), da lista CAN da PDM."""
        found = {}
        while True:
            page = self.request(CAN_LIST, bytes([len(found)]), 0.5, 9)
            if page is None:
                raise RuntimeError("A PDM não respondeu à lista CAN")
            for at in range(3, len(page), 17):
                can_id, size, data, count, age = struct.unpack_from("<IB8sHH", page, at)
                found[can_id] = (size, data, count, age)
            if len(found) >= page[0]:
                return found

    def status(self):
        return self.messages()[STATUS_ID][1]

    def wait_status(self, condition, timeout=3):
        """Espera uma mensagem 102 que atenda à condição. Devolve (se veio, a última lida)."""
        end = base.time.monotonic() + timeout
        while True:
            data = self.status()
            if condition(data) or base.time.monotonic() >= end:
                return condition(data), data
            self.run(0.03)

    def send_can(self, can_id, data):
        self.can_test(SEND, can_id & 0xFF, can_id >> 8, *data)
        self.run(0.02)

    def stats(self):
        reply = self.can_test(READ)
        registers = struct.unpack_from("<3I", reply, 1)
        return registers, *(struct.unpack_from("<4H", reply, at) for at in (13, 21, 29))


def show(data):
    return f"estado {GENERAL[data[1]] if data[1] < 5 else data[1]}, bytes {data.hex(' ')}"


def format_and_timing(board, report):
    version = board.request(VERSION, b"", 0.5, 9)
    (mcr, btr, _), *_ = board.stats()
    report.add("Modo da CAN", "loopback sem tocar nos fios, uma tentativa por envio, volta sozinha do bus-off",
               f"MCR 0x{mcr:08X}, BTR 0x{btr:08X}", btr >> 30 == 3 and mcr & 0x50 == 0x50)

    messages = board.messages()
    for can_id in (STATUS_ID, CURRENTS_ID, BOARD_ID):
        size, data = messages.get(can_id, (0, b""))[:2]
        report.add(f"Mensagem {can_id}", "ID padrão de 11 bits, 8 bytes", f"{size} bytes: {data.hex(' ')}",
                   size == 8 and can_id | EXTENDED not in messages)
    data = messages[STATUS_ID][1]
    report.add("102 com tudo desligado", "tudo em zero, e a versão nos bytes 6 e 7",
               f"{show(data)}, versão {data[6]}.{data[7]}", data[1:6] == bytes(5) and data[6:8] == version[1:3])
    report.add("103 sem calibração", "zero", messages[CURRENTS_ID][1].hex(" "), messages[CURRENTS_ID][1] == bytes(8))

    board.run(1.1)                       # uma 105 nova
    t, data = board.fresh(), board.messages()[BOARD_ID][1]
    celsius, volts, seconds = ms3(data, 0, 2, divide=10, signed=True), ms3(data, 2, 2, divide=1000), ms3(data, 4, 2)
    report.add("105 igual à telemetria", f"{t.mcu_temp_c} °C, {t.vdda_mv / 1000} V, {t.uptime_ms // 1000} s",
               f"pela conta da MS3: {celsius} °C, {volts} V, {seconds:.0f} s; bytes {data.hex(' ')}",
               abs(celsius - t.mcu_temp_c) <= 3 and abs(volts - t.vdda_mv / 1000) <= 0.02
               and 0 <= t.uptime_ms / 1000 - seconds <= 2.5 and data[6:] == bytes(2))

    board.can_test(CLEAR)
    board.run(10)
    _, *both = board.stats()
    *both, (frames, shortest, longest, _) = both
    report.add("Intervalo da 105, 10 s", "1 s, de 995 a 1005 ms", f"{frames} mensagens, {shortest} a {longest} ms",
               9 <= frames <= 11 and shortest >= 995 and longest <= 1005)
    for can_id, (frames, shortest, longest, skipped) in zip((STATUS_ID, CURRENTS_ID), both):
        report.add(f"Intervalo da {can_id}, 10 s", "100 ms, de 95 a 105, contador sempre somando 1",
                   f"{frames} mensagens, {shortest} a {longest} ms, {skipped} saltos",
                   98 <= frames <= 103 and shortest >= 95 and longest <= 105 and skipped == 0)


def megasquirt_still_heard(board, report):
    """Mensagens da Megasquirt entram pelo mesmo caminho enquanto a PDM envia as dela."""
    board.can_test(CLEAR)
    frames = {1520: bytes([1, 2, 3, 4, 5, 6, 0, 0]), 1553: bytes([30, 0, 0, 0, 0, 0, 7, 8]), 1572: bytes(8)}
    before = board.messages()
    for _ in range(20):
        for can_id, data in frames.items():
            board.send_can(can_id, data)
    after = board.messages()
    counts = {i: after[i][2] - (before[i][2] if i in before else 0) for i in frames}
    skipped = board.stats()[1][3]
    report.add("20 vezes 1520, 1553 e 1572, com a PDM enviando", "todas chegam iguais, e a 102 não falha",
               f"{counts}, {skipped} saltos na 102",
               all(counts[i] == 20 and after[i][1] == frames[i] for i in frames) and skipped == 0)
    t = board.fresh()
    report.add("Duty 30 na 1553", "a lógica da PDM usa o valor", f"{t.can_pwm[0]}%", t.can_pwm[0] == 30)
    board.send_can(1553, bytes(8))

    board.send_can(1572, bytes([0, 0, 1 << 2, 0, 0, 0, 0, 0]))
    ok, data = board.wait_status(lambda d: d[2] == ON_BIT["PC7"])
    report.add("1572 liga a PC7", "bit 0 do byte 2 da 102", show(data), ok)
    board.send_can(1572, bytes(8))
    board.send_can(1574, bytes([0, 0, 0, 0, 0, 50, 0, 0]))
    ok, data = board.wait_status(lambda d: d[2] == RELAY_BIT)
    report.add("1574 liga o relé PC12", "bit 6 do byte 2", show(data), ok)
    board.send_can(1574, bytes(8))
    ok, data = board.wait_status(lambda d: d[2] == 0)
    report.add("As duas desligadas", "byte 2 em zero", show(data), ok)


def outputs_and_currents(board, report):
    for pin in PINS:
        board.set({**all_pins(0), pin: 50}, all_pins(NORMAL))
        ok, data = board.wait_status(lambda d: d[2] == ON_BIT[pin])
        report.add(f"Só a {pin} ligada", f"byte 2 = 0x{ON_BIT[pin]:02X}", show(data), ok and data[1] == 0)

    # O teste usa 10 mA por contagem, com o zero em 100.
    amps = {"PC7": 10.0, "PC6": 15.0, "PB14": 19.0, "PC8": 5.1}
    restart(board, all_pins(50))
    board.set(counts={pin: base.ZERO + round(a * 100) for pin, a in amps.items()})
    board.run(0.4)
    data = board.messages()[CURRENTS_ID][1]
    read = {pin: ms3(data, 2 * i, 2, divide=10) for i, pin in enumerate(PINS)}
    report.add("103 com uma corrente em cada saída", ", ".join(f"{p} {a} A" for p, a in amps.items()),
               f"pela conta da MS3: {', '.join(f'{p} {a} A' for p, a in read.items())}; bytes {data.hex(' ')}", read == amps)


def always_on(board, report):
    board.run(2.2)
    t, data = board.fresh(), board.messages()[ALWAYS_ON_ID][1]
    read = [ms3(data, i, 1, divide=10) for i in range(len(ALWAYS_ON))]
    names = [a[0] if a else "sensores" for a in ALWAYS_ON]
    expected = [min(max(getattr(t, a[2])[a[3]] - base.ZERO, 0) / 100, 25.5) if a else 0 for a in ALWAYS_ON]
    report.add("109 com a calibração de teste nas AlwaysOn",
               "igual às contagens da telemetria: " + ", ".join(f"{n} {e:.1f} A" for n, e in zip(names, expected)),
               f"{', '.join(f'{n} {r} A' for n, r in zip(names, read))}; bytes {data.hex(' ')}",
               all(abs(r - e) <= 0.3 for r, e in zip(read, expected)) and read[5] == 0 and data[7] == 0)


def calibrated(image):
    """Calibração de teste também nas AlwaysOn: 10 mA por contagem."""
    image = bytearray(image)
    for index in (a[1] for a in ALWAYS_ON if a):
        struct.pack_into("<fH", image, base.OUTPUTS_AT + base.OUTPUT_SIZE * index + 52, 0.01, base.ZERO)
    return bytes(image)


def cut_and_blocked(board, report):
    for i, pin in enumerate(PINS):
        restart(board, all_pins(50))
        board.set(counts={**all_pins(NORMAL), pin: HIGH})
        ok, data = board.wait_status(lambda d: d[1] == 2 and d[3] == 0x10 << i)
        on = sum(bit for p, bit in ON_BIT.items() if p != pin)
        report.add(f"Corte só na {pin}", f"estado cortada, byte 3 = 0x{0x10 << i:02X}, ela sai do byte 2", show(data),
                   ok and data[2] == on)
    restart(board, all_pins(50))
    board.set(counts=all_pins(HIGH))
    ok, data = board.wait_status(lambda d: d[1] == 3 and d[3] & 0xD0 == 0xD0, 8)
    report.add("Corrente alta sem parar", "estado bloqueada em PC7, PB14 e PC8", show(data), ok)
    restart(board, all_pins(0))
    ok, data = board.wait_status(lambda d: d[1:6] == bytes(5))
    report.add("Depois de rearmar", "volta ao normal", show(data), ok)


def warnings(board, report):
    for i, pin in enumerate(PINS):
        restart(board, all_pins(50))
        board.set(counts={**all_pins(NORMAL), pin: HIGH})
        ok, data = board.wait_status(lambda d: d[1] == 1 and d[3] == 1 << i)
        report.add(f"Aviso só na {pin}", f"estado aviso, byte 3 = 0x{1 << i:02X}, todas ligadas", show(data),
                   ok and data[2] == sum(ON_BIT.values()))
    restart(board, all_pins(0))


def shorts(board, report):
    for i in range(4):
        board.can_test(SHORTS, 1 << i)
        ok, data = board.wait_status(lambda d: d[5] == 1 << i)
        report.add(f"Curto com o +12 V na SW{i + 1}", f"byte 5 = 0x{1 << i:02X}, estado aviso", show(data), ok and data[1] == 1)
    board.can_test(SHORTS, 0)


def stopped_tasks(board, report):
    reply = board.request(HEARTBEAT, b"", 0.5, 9)
    report.add("Vigia depois de gravar a configuração", "nenhum alarme falso desde que a PDM ligou",
               f"paradas {reply[1]}, já pararam {reply[2]}, envio {reply[3]}", reply[1:4] == b"\0\0\1")
    # Servos e leitura têm prioridade maior: presas em um laço, param também as saídas.
    for bit, name, expected in ((0, "saídas", 0b001), (1, "servos", 0b011), (2, "leitura de corrente", 0b101)):
        board.can_test(CLEAR)
        board.can_test(HOLD, 1 << bit)
        ok, data = board.wait_status(lambda d: d[4] == expected, 3)
        reply = board.request(HEARTBEAT, b"", 0.5, 9)
        report.add(f"Tarefa presa: {name}", f"estado tarefa parada, byte 4 = {expected:03b}, e o comando 0x19 igual",
                   f"{show(data)}, 0x19 diz {reply[1]:03b}", ok and data[1] == 4 and reply[1] == expected)
        ok, data = board.wait_status(lambda d: d[4] == 0, 5)
        frames, shortest, longest, skipped = board.stats()[1]
        report.add(f"A tarefa {name} volta", "estado normal, e a 102 não parou de sair",
                   f"{show(data)}, intervalo de {shortest} a {longest} ms, {skipped} saltos",
                   ok and data[1] == 0 and shortest >= 95 and longest <= 105 and skipped == 0)


def test(port, folder):
    folder.mkdir(parents=True, exist_ok=True)
    board, report = CanBoard(port), Report()
    if not board.wait(lambda t: True, 3):
        raise RuntimeError("Sem telemetria. Confira a porta, os fios e o firmware")
    board.can_test(HOLD, 0)
    board.run(1.2)                       # as primeiras mensagens
    original = board.read_config()
    (folder / "configuracao_original.bin").write_bytes(original)
    try:
        format_and_timing(board, report)
        megasquirt_still_heard(board, report)
        shorts(board, report)
        for mode, tests in ((PROTECT, (outputs_and_currents, always_on, cut_and_blocked)), (WARN, (warnings,))):
            board.write_config(calibrated(test_config(original, mode)))
            board.start()
            for run in tests:
                run(board, report)
            restart(board, all_pins(0))
            board.stop()
            board.run(0.3)
        stopped_tasks(board, report)
    finally:
        board.can_test(HOLD, 0)
        board.can_test(SHORTS, 0)
        if board.testing:
            restart(board, all_pins(0))
        board.stop()
        board.run(0.3)
        board.write_config(original)
    report.add("Configuração original de volta", "igual à do começo", "comparada byte a byte",
               board.read_config() == original)
    report.write(folder / "resultado.md")
    print(f"{len(report.rows)} testes, {report.failed()} falhas. Resultado em {folder}")
    return report.failed()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("porta", nargs="?")
    parser.add_argument("--virtual", action="store_true", help="usa a placa virtual, sem nada ligado")
    parser.add_argument("--sim", action="store_true", help="não pergunta antes de ligar as saídas")
    args = parser.parse_args()
    if args.virtual:
        sys.path.insert(0, str(base.ROOT / "Testes" / "Simulacao"))
        from placa_virtual import VirtualBoard
        port = VirtualBoard()
        base.time = port                 # o script segue o relógio da placa virtual
        return test(port, base.ROOT / "build" / "simulacao" / "can")
    if not args.porta:
        parser.error("diga a porta, como COM4, ou use --virtual")
    if not args.sim and input("As saídas PC7, PC6, PB14, PB12, PC8 e o relé PC12 vão ligar. 12 V desligados e nenhum "
                              "atuador conectado? Digite SIM: ").strip().upper() != "SIM":
        raise SystemExit("Cancelado.")
    import serial
    with serial.Serial(args.porta, 115200, timeout=0.01, write_timeout=1) as port:
        return test(port, base.ROOT / "build" / "placa" / "can")


if __name__ == "__main__":
    sys.exit(1 if main() else 0)
