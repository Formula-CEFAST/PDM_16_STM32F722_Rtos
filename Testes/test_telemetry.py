"""Compila o empacotador da PDM com gcc e confere se o leitor do PC entende o mesmo pacote."""

import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Uart" / "Host"))
import pdm_telemetry as tel


def packet_from_firmware():
    exe = ROOT / "build" / "test_telemetry.exe"    # fora do git
    exe.parent.mkdir(exist_ok=True)
    subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    f"-I{ROOT / 'Core/App/Uart'}", str(ROOT / "Testes/test_telemetry.c"),
                    str(ROOT / "Core/App/Uart/telemetry_packet.c"), "-o", str(exe)], check=True)
    return bytes.fromhex(subprocess.run([str(exe)], check=True, capture_output=True,
                                        text=True).stdout)


class TelemetryTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.payload = packet_from_firmware()

    def test_every_field(self):
        t = tel.decode(self.payload)
        self.assertEqual((t.short_to_vbat, t.uptime_ms, t.vdda_mv, t.mcu_temp_c),
                         (5, 0x12345678, 3300, -12.5))
        self.assertEqual(t.sw_current, ((101, 102), (201, 202), (301, 302), (401, 4095)))
        self.assertEqual((t.sw_voltage, t.sw_temp), ((11, 12, 13, 14), (21, 22, 23, 24)))
        self.assertEqual((t.sw5, t.sw6), ((51, 52, 53, 54), (61, 62, 63, 64)))
        self.assertEqual((t.sensor_current, t.spare_mv), (1234, (1001, 1002, 1003, 1004)))
        self.assertEqual(list(t.pwm.values()), [1, 25, 50, 75, 100])
        self.assertEqual([n for n, on in t.pins.items() if on], ["BUCK_2 PB12", "PC11", "PC9"])
        self.assertEqual([i for i, on in enumerate(t.can_out) if on], [1, 7])
        self.assertEqual(t.can_pwm, (0, 10, 20, 30, 40, 50, 60, 100))
        self.assertEqual((t.adc1_rejected, t.adc2_overruns), (7, 65535))
        self.assertEqual(t.protection, {
            "PC7": ("normal", False, 0, 0, 0, 0), "PC6": ("cortada", True, 255, 1000, 4095, 650),
            "PB14": ("contando", False, 2, 3, 4, 5), "PC8": ("bloqueada", False, 3, 4, 2000, 65535)})

    def test_wrong_version_or_size(self):
        for bad in (b"", b"\x01" + self.payload[1:], self.payload[:-1], self.payload + b"\0"):
            with self.assertRaises(ValueError):
                tel.decode(bad)

    def test_stream_byte_by_byte_with_noise(self):
        good = tel.make_frame(0x90, 7, self.payload)
        broken = bytearray(tel.make_frame(0x90, 8, self.payload))
        broken[20] ^= 1
        stream = b"\x00\xaa\xaa\x55\xff" + good + bytes(broken) + b"\xaa" + good + good
        reader = tel.FrameReader()
        frames = []
        for byte in stream:
            frames += reader.feed(bytes([byte]))
        self.assertEqual(frames, [(0x90, 7, self.payload)] * 3)
        self.assertGreaterEqual(reader.bad, 1)
        whole = tel.FrameReader()
        self.assertEqual(whole.feed(stream), frames)


if __name__ == "__main__":
    unittest.main()
