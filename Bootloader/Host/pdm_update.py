"""PDM STM32F722 bootloader client. Requires pyserial."""

import argparse
import struct
import time
import zlib
from pathlib import Path

import serial

MARKER = b"\xaa\x55"
HEADER = struct.Struct("<2sBBHH")
GET_INFO, BEGIN, WRITE, END, RESET = 1, 3, 4, 5, 6
TARGET_ID, APP_ADDRESS, CAPACITY = 0x0722, 0x08010000, 448 * 1024
VECTOR_BYTES = 480
ERASE_TIMEOUT = 30  # Apaga ate 5 setores antes de responder.
CHUNK_SIZE = 248  # Largest multiple of 8 that fits after the 4-byte offset.


def make_frame(command, sequence, payload=b""):
    body = HEADER.pack(MARKER, 1, command, sequence, len(payload)) + payload
    return body + struct.pack("<I", zlib.crc32(body[2:]))


def exchange(port, command, sequence, data, response_bytes, timeout=1):
    port.timeout = timeout
    port.write(make_frame(command, sequence, data))
    raw = port.read(HEADER.size + response_bytes + 4)
    if not raw:
        raise TimeoutError(f"Comando 0x{command:02X} sem resposta")
    if len(raw) != HEADER.size + response_bytes + 4:
        raise ValueError(f"Comando 0x{command:02X}: resposta incompleta ({len(raw)} bytes)")
    if HEADER.unpack_from(raw) != (MARKER, 1, command | 0x80, sequence, response_bytes):
        raise ValueError("Comando, sequência ou cabeçalho inesperado")
    if zlib.crc32(raw[2:-4]) != int.from_bytes(raw[-4:], "little"):
        raise ValueError("CRC inválido na resposta")
    return raw[HEADER.size:-4]


def identify(port, wait_seconds=0):
    deadline = time.monotonic() + wait_seconds
    while True:
        port.reset_input_buffer()
        try:
            payload = exchange(port, GET_INFO, 1, b"", 29, 0.1 if wait_seconds else 0.6)
            break
        except TimeoutError:
            if time.monotonic() >= deadline:
                raise
    status, major, minor, patch, version, target, addr, size = struct.unpack("<B7I", payload)
    if (status, version, target, addr, size) != (0, 1, TARGET_ID, APP_ADDRESS, CAPACITY):
        raise ValueError(f"Perfil inesperado: status {status}, protocolo {version}, "
                         f"alvo 0x{target:04X}, base 0x{addr:08X}, capacidade {size}")
    print(f"GET_INFO CRC válido: {major}.{minor}.{patch}, alvo 0x{target:04X}, "
          f"base 0x{addr:08X}, capacidade {size} bytes")
    return major, minor, patch


def check_image(data):
    if not VECTOR_BYTES + 2 <= len(data) <= CAPACITY:
        raise ValueError("O tamanho do BIN não cabe no slot da PDM F722")
    stack, reset = struct.unpack_from("<II", data)
    if (not 0x20000000 < stack <= 0x20040000 or stack % 8 or not reset & 1
            or not APP_ADDRESS + VECTOR_BYTES <= (reset & ~1) <= APP_ADDRESS + len(data) - 2):
        raise ValueError("Vetores inválidos. Use o BIN da aplicação em 0x08010000")


def update(port, data, interrupt_after=None, progress=print):
    check_image(data)
    if interrupt_after is not None and not 0 < interrupt_after * CHUNK_SIZE < len(data):
        raise ValueError("A interrupção de teste deve deixar a imagem incompleta")
    checksum = zlib.crc32(data)
    confirmed = 0
    try:
        reply = exchange(port, BEGIN, 2, struct.pack("<II", len(data), checksum), 1, ERASE_TIMEOUT)
        if reply[0] != 0:
            raise ValueError(f"BEGIN_UPDATE rejeitado, status {reply[0]}")
        sequence = 3
        for block, offset in enumerate(range(0, len(data), CHUNK_SIZE), start=1):
            chunk = data[offset:offset + CHUNK_SIZE]
            payload = struct.pack("<I", offset) + chunk
            status, reported = struct.unpack("<BI", exchange(port, WRITE, sequence, payload, 5, 2))
            if status != 0 or reported != offset + len(chunk):
                raise ValueError(f"WRITE_CHUNK no offset {offset}, status {status}, total {reported}")
            sequence += 1
            confirmed = reported
            progress(f"Confirmados {confirmed}/{len(data)} bytes")
            if block == interrupt_after:
                print("Interrupção de teste antes do END_UPDATE.")
                return
        status, actual = struct.unpack("<BI", exchange(port, END, sequence, b"", 5, 15))
        if status != 0 or actual != checksum:
            raise ValueError(f"END_UPDATE falhou, status {status}, CRC Flash 0x{actual:08X}")
    except (OSError, ValueError) as error:
        raise ValueError(f"{error}. Último total confirmado: {confirmed} bytes. "
                         "Reinicie a transferência desde BEGIN_UPDATE.") from error
    print(f"Imagem confirmada, CRC Flash 0x{actual:08X}.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("porta")
    parser.add_argument("--aguardar-reset", action="store_true",
                        help="Tenta só GET_INFO por até 30 s para permitir reset físico")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("info")
    write = commands.add_parser("update")
    write.add_argument("bin", type=Path)
    write.add_argument("--interromper-apos", type=int, metavar="BLOCOS")
    reset = commands.add_parser("reset")
    reset.add_argument("modo", choices=("app", "boot"))
    args = parser.parse_args()
    try:
        data = None
        if args.command == "update":
            with args.bin.open("rb") as source:
                data = source.read(CAPACITY + 1)
            check_image(data)
        with serial.Serial(args.porta, 115200, timeout=1, write_timeout=1) as port:
            version = identify(port, 30 if args.aguardar_reset else 0)
            if args.command == "info":
                return
            if version < (0, 2, 0):
                raise ValueError("Versão de bootloader sem atualização/reset")
            if args.command == "update":
                update(port, data, args.interromper_apos)
            else:
                mode = 1 if args.modo == "boot" else 0
                reply = exchange(port, RESET, 2, bytes([mode]), 2)
                if reply != bytes([0, mode]):
                    raise ValueError(f"RESET rejeitado: {reply.hex()}")
                print("RESET confirmado.")
    except (OSError, ValueError) as error:
        raise SystemExit(f"{args.porta}: {error}") from error


if __name__ == "__main__":
    main()
