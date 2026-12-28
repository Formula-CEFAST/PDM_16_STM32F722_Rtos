"""Compila a lógica das saídas, a sobrecorrente e a gravação da configuração com gcc e roda os testes no PC."""

import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "Core" / "App"


def run(name, *sources):
    exe = ROOT / "build" / f"{name}.exe"    # fora do git
    exe.parent.mkdir(exist_ok=True)
    subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-DCONFIG_FLASH_FAKE", f"-I{APP}",
                    f"-I{ROOT / 'Testes' / 'can_falso'}",
                    str(ROOT / "Testes" / f"{name}.c"), *(str(APP / s) for s in sources),
                    "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)


run("test_output_logic", "Saidas/output_logic.c", "Config/pdm_config.c")
run("test_config_store", "Config/config_store.c", "Config/pdm_config.c", "BootProtocol/boot_crc.c")
run("test_overcurrent", "Saidas/overcurrent.c")
run("test_output_protection", "Saidas/output_protection.c", "Saidas/overcurrent.c", "Config/pdm_config.c")
run("test_version", "Uart/version_packet.c")
run("test_heartbeat")
run("test_can_tx", "Can/can_tx.c")
run("test_pdm_messages", "Can/pdm_messages.c")
