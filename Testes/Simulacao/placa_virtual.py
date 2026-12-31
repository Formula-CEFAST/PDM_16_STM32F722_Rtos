"""Compila o firmware de teste para o PC e o apresenta como uma porta serial, com relógio próprio."""

import ctypes
import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
APP = ROOT / "Core" / "App"
SOURCES = ("app_data.c", "Config/pdm_config.c", "Saidas/output_control.c", "Saidas/output_logic.c",
           "Saidas/output_protection.c", "Saidas/overcurrent.c", "Saidas/driver_cfg.c", "Saidas/servo.c",
           "Can/can_manager.c", "Can/can_monitor.c", "Can/can_tx.c", "Can/pdm_messages.c",
           "Vigia/heartbeat.c", "Vigia/heartbeat_task.c", "BootProtocol/boot_crc.c",
           "BootProtocol/boot_frame.c", "BootProtocol/boot_receiver.c", "Uart/can_list.c", "Uart/can_test.c",
           "Uart/config_link.c", "Uart/current_sim.c", "Uart/heartbeat_link.c", "Uart/output_test.c",
           "Uart/protection_link.c", "Uart/telemetry.c", "Uart/telemetry_packet.c", "Uart/version_link.c",
           "Uart/version_packet.c")


class VirtualBoard:
    """O mínimo de serial.Serial, e o relógio: o tempo só anda quando não há bytes para ler."""

    def __init__(self):
        library = ROOT / "build" / "simulacao" / "placa_virtual.dll"
        library.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["gcc", "-shared", "-fPIC", "-std=gnu11", "-O1", "-Wall", "-DPDM_CORRENTE_SIMULADA",
                        "-DPDM_CAN_LOOPBACK", "-DCAN_FALSO_COM_HAL", f"-I{ROOT / 'Testes' / 'can_falso'}",
                        f"-I{HERE / 'hal_falso'}", f"-I{APP}", f"-I{ROOT / 'Core' / 'Inc'}",
                        str(HERE / "placa_virtual.c"), *(str(APP / s) for s in SOURCES), "-lm", "-o", str(library)],
                       check=True)
        self.firmware = ctypes.CDLL(str(library))
        self.firmware.Placa_Start()
        self.input = ctypes.create_string_buffer(4096)
        self.pending = b""
        self.now_ms = 0

    def monotonic(self):
        return self.now_ms / 1000

    @property
    def in_waiting(self):
        return len(self.pending)

    def write(self, data):
        self.firmware.Placa_Write(bytes(data), len(data))

    def read(self, count):
        if not self.pending:
            self.firmware.Placa_Step()
            self.now_ms += 1
            size = self.firmware.Placa_Read(self.input)
            self.pending = self.input.raw[:size]
        data, self.pending = self.pending[:count], self.pending[count:]
        return data
