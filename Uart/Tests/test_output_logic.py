"""Compila a lógica das saídas com gcc e roda os testes no PC."""

import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
exe = ROOT / "build" / "test_output_logic.exe"    # fora do git
exe.parent.mkdir(exist_ok=True)
subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", f"-I{ROOT / 'Core/App'}",
                str(ROOT / "Uart/Tests/test_output_logic.c"), str(ROOT / "Core/App/output_logic.c"),
                str(ROOT / "Core/App/pdm_config.c"), "-lm", "-o", str(exe)], check=True)
subprocess.run([str(exe)], check=True)
