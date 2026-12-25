"""Exercise the F722 CLI without opening a serial port."""

import struct
import sys
import unittest
from unittest.mock import patch
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Host"))
import pdm_update as pdm

IMAGE = bytearray(503)
struct.pack_into("<II", IMAGE, 0, 0x20040000, (pdm.APP_ADDRESS + pdm.VECTOR_BYTES) | 1)


class SerialModel:
    def __init__(self, transfer_fault=False, target=pdm.TARGET_ID, reset_status=0, lost_replies=0):
        self.lost_replies = lost_replies
        self.reset_status = reset_status
        self.transfer_fault = transfer_fault
        self.target = target
        self.ops = []
        self.data = bytearray()
        self.response = b""

    def reset_input_buffer(self):
        self.response = b""

    def write(self, frame):
        marker, version, op, sequence, length = struct.unpack_from("<2sBBHH", frame)
        assert (marker, version, length) == (b"\xaa\x55", 1, len(frame) - 12)
        assert zlib.crc32(frame[2:-4]) == int.from_bytes(frame[-4:], "little")
        payload = frame[8:-4]
        self.ops.append(op)
        if op == pdm.GET_INFO:
            reply = struct.pack("<B7I", 0, 0, 2, 0, 1, self.target, pdm.APP_ADDRESS, pdm.CAPACITY)
        elif op == pdm.BEGIN:
            assert struct.unpack("<II", payload) == (len(IMAGE), zlib.crc32(IMAGE))
            reply = bytes(1)
        elif op == pdm.WRITE:
            assert int.from_bytes(payload[:4], "little") == len(self.data)
            self.data.extend(payload[4:])
            reply = struct.pack("<BI", 0, len(self.data))
        elif op == pdm.END:
            assert self.data == IMAGE
            reply = struct.pack("<BI", 0, zlib.crc32(self.data))
        elif op == pdm.RESET:
            reply = bytes([self.reset_status, payload[0]])
        else:
            raise AssertionError(op)
        header = struct.pack("<2sBBHH", marker, 1, op | 0x80, sequence, len(reply))
        crc = zlib.crc32((header + reply)[2:])
        if self.transfer_fault and op == pdm.WRITE:
            crc ^= 1
        self.response = header + reply + struct.pack("<I", crc)
        if self.lost_replies:
            self.lost_replies -= 1
            self.response = self.response[:5]
        return len(frame)

    def read(self, size):
        return self.response[:size]


class TestClient(unittest.TestCase):
    def test_full_update_with_short_final_chunk(self):
        port = SerialModel()
        self.assertEqual(pdm.identify(port), (0, 2, 0))
        pdm.update(port, IMAGE, progress=lambda done, total: None)
        self.assertEqual(port.ops, [pdm.GET_INFO, pdm.BEGIN, pdm.WRITE, pdm.WRITE, pdm.WRITE, pdm.END])
        self.assertEqual(port.data, IMAGE)

    def test_partial_transfer_sends_no_end(self):
        port = SerialModel()
        pdm.update(port, IMAGE, 2, progress=lambda done, total: None)
        self.assertEqual(port.ops, [pdm.BEGIN, pdm.WRITE, pdm.WRITE])
        self.assertEqual(len(port.data), 496)

    def test_bad_crc_does_not_retry(self):
        port = SerialModel(transfer_fault=True)
        with self.assertRaisesRegex(ValueError, "CRC"):
            pdm.update(port, IMAGE, progress=lambda done, total: None)
        self.assertEqual(port.ops, [pdm.BEGIN, pdm.WRITE])

    def test_wrong_target_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "Perfil"):
            pdm.identify(SerialModel(target=0x0101))

    def test_invalid_vectors_rejected_before_begin(self):
        port = SerialModel()
        with self.assertRaisesRegex(ValueError, "Vetores"):
            pdm.update(port, bytes(len(IMAGE)), progress=lambda done, total: None)
        self.assertFalse(port.ops)

    def test_enter_bootloader(self):
        port = SerialModel()
        self.assertEqual(pdm.enter_bootloader(port), (0, 2, 0))
        self.assertEqual(port.ops, [pdm.RESET, pdm.GET_INFO])

    def test_lost_reset_reply_is_tolerated(self):
        port = SerialModel(lost_replies=1)
        self.assertEqual(pdm.enter_bootloader(port), (0, 2, 0))
        self.assertEqual(port.ops, [pdm.RESET, pdm.GET_INFO])

    def test_refused_when_output_is_active(self):
        port = SerialModel(reset_status=pdm.OUTPUT_ACTIVE)
        with self.assertRaisesRegex(ValueError, "saída ligada"):
            pdm.enter_bootloader(port)
        self.assertEqual(port.ops, [pdm.RESET])


class ConfirmTest(unittest.TestCase):
    def test_only_sim_continues(self):
        for answer in ("", "n", "s", "não"):
            with patch("builtins.input", return_value=answer), self.assertRaises(SystemExit):
                pdm.confirm_update("app.bin")
        with patch("builtins.input", side_effect=EOFError), self.assertRaises(SystemExit):
            pdm.confirm_update("app.bin")
        with patch("builtins.input", return_value=" sim "):
            pdm.confirm_update("app.bin")


if __name__ == "__main__":
    unittest.main()
