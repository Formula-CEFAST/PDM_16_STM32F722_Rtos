"""Compila a lógica das saídas e a gravação da configuração com gcc e roda os testes no PC."""

import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / "Core" / "App"


def run(name, *sources):
    exe = ROOT / "build" / f"{name}.exe"    # fora do git
    exe.parent.mkdir(exist_ok=True)
    subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-DCONFIG_FLASH_FAKE", f"-I{APP}",
                    str(ROOT / "Uart" / "Tests" / f"{name}.c"), *(str(APP / s) for s in sources),
                    "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)


run("test_output_logic", "output_logic.c", "pdm_config.c")
run("test_config_store", "config_store.c", "pdm_config.c", "BootProtocol/boot_crc.c")
