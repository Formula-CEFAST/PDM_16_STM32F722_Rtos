"""Recebe a telemetria da PDM F722 pela UART. Precisa de pyserial.

Uso: python pdm_telemetry.py COM4 [--segundos 600]
"""

import argparse
import struct
import time
import zlib
from collections import namedtuple

MARKER = b"\xaa\x55"
HEADER = struct.Struct("<2sBBHH")
TELEMETRY = 0x10
RESPONSE = 0x80
MAX_PAYLOAD = 256
PACKET_VERSION = 2
# O mesmo formato de Core/App/Uart/telemetry_packet.c
PACKET = struct.Struct("<BBIHh8H4H4H4H4HH4H5BBB8BHHBBHHHBBHHHBBHHHBBHHH")
PWM_NAMES = ("PB14", "PB15", "PC6", "PC7", "PC8")
PROTECTED_NAMES = ("PC7", "PC6", "PB14", "PC8")
PROTECTION_STATES = ("normal", "contando", "aviso", "cortada", "bloqueada")
PIN_NAMES = ("BUCK_2 PB12", "Alternador PC12", "PA8", "PA9", "PA10", "PB13", "PC11", "PC9")

Telemetry = namedtuple("Telemetry", "short_to_vbat uptime_ms vdda_mv mcu_temp_c sw_current "
                       "sw_voltage sw_temp sw5 sw6 sensor_current spare_mv pwm pins can_out "
                       "can_pwm adc1_rejected adc2_overruns protection")
# peak em contagens do ADC; longest_ms = maior tempo seguido acima do limite
Protection = namedtuple("Protection", "state no_reading retries trips peak longest_ms")


def make_frame(command, sequence, payload=b""):
    body = HEADER.pack(MARKER, 1, command, sequence, len(payload)) + payload
    return body + struct.pack("<I", zlib.crc32(body[2:]))


def decode(payload):
    if not payload or payload[0] != PACKET_VERSION:
        raise ValueError(f"Versão de pacote desconhecida: {payload[:1].hex() or 'vazio'}")
    if len(payload) != PACKET.size:
        raise ValueError(f"Pacote com {len(payload)} bytes, esperado {PACKET.size}")
    v = PACKET.unpack(payload)
    return Telemetry(
        short_to_vbat=v[1], uptime_ms=v[2], vdda_mv=v[3], mcu_temp_c=v[4] / 10,
        sw_current=tuple(zip(v[5:13:2], v[6:13:2])), sw_voltage=v[13:17], sw_temp=v[17:21],
        sw5=v[21:25], sw6=v[25:29], sensor_current=v[29], spare_mv=v[30:34],
        pwm=dict(zip(PWM_NAMES, v[34:39])),
        pins={name: bool(v[39] >> bit & 1) for bit, name in enumerate(PIN_NAMES)},
        can_out=tuple(bool(v[40] >> bit & 1) for bit in range(8)), can_pwm=v[41:49],
        adc1_rejected=v[49], adc2_overruns=v[50],
        protection={name: Protection(PROTECTION_STATES[v[at] & 0x7F], bool(v[at] & 0x80), *v[at + 1:at + 5])
                    for name, at in zip(PROTECTED_NAMES, range(51, 71, 5))})


class FrameReader:
    """Separa os quadros válidos do fluxo de bytes e conta os que falharam."""

    def __init__(self):
        self.buffer = bytearray()
        self.bad = 0

    def feed(self, data):
        self.buffer += data
        frames = []
        while True:
            start = self.buffer.find(MARKER)
            if start < 0:
                # O último byte pode ser a primeira metade do marcador.
                del self.buffer[:-1 if self.buffer[-1:] == MARKER[:1] else None]
                return frames
            del self.buffer[:start]
            if len(self.buffer) < HEADER.size:
                return frames
            _, version, command, sequence, length = HEADER.unpack_from(self.buffer)
            if version != 1 or length > MAX_PAYLOAD:
                self.bad += 1
                del self.buffer[:2]
                continue
            size = HEADER.size + length + 4
            if len(self.buffer) < size:
                return frames
            body = bytes(self.buffer[:size])
            if zlib.crc32(body[2:-4]) != int.from_bytes(body[-4:], "little"):
                self.bad += 1
                del self.buffer[:2]
                continue
            del self.buffer[:size]
            frames.append((command, sequence, body[HEADER.size:-4]))


def receive(port, seconds, on_packet):
    """Pede a telemetria a cada segundo. Devolve (recebidos, perdidos, quadros ruins)."""
    reader = FrameReader()
    received = lost = 0
    last = None
    sequence = 0
    port.reset_input_buffer()
    end = time.monotonic() + seconds
    next_request = 0
    while time.monotonic() < end:
        if time.monotonic() >= next_request:
            port.write(make_frame(TELEMETRY, sequence))
            sequence = (sequence + 1) & 0xFFFF
            next_request = time.monotonic() + 1
        for command, number, payload in reader.feed(port.read(port.in_waiting or 1)):
            if command != TELEMETRY | RESPONSE:
                continue
            if last is not None:
                lost += (number - last - 1) & 0xFFFF
            last = number
            received += 1
            on_packet(decode(payload))
    return received, lost, reader.bad


def main():
    import serial
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("porta")
    parser.add_argument("--segundos", type=float, default=10)
    args = parser.parse_args()

    def show(t):
        on = [f"{name} {duty}%" for name, duty in t.pwm.items() if duty]
        on += [name for name, high in t.pins.items() if high]
        over = [f"{name} {p.state}" for name, p in t.protection.items() if p.state != "normal"]
        print(f"{t.uptime_ms / 1000:9.1f} s  VDDA {t.vdda_mv} mV  {t.mcu_temp_c:.1f} C  "
              f"SW1-4 {[pair[0] for pair in t.sw_current]}  ligadas: {', '.join(on) or 'nenhuma'}"
              f"{'  sobrecorrente: ' + ', '.join(over) if over else ''}")

    with serial.Serial(args.porta, 115200, timeout=0.05, write_timeout=1) as port:
        received, lost, bad = receive(port, args.segundos, show)
    print(f"{received} pacotes, {lost} perdidos, {bad} quadros ruins")


if __name__ == "__main__":
    main()
