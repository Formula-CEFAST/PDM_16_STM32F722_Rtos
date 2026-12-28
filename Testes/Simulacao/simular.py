"""Compila a simulação das correntes com o firmware de verdade e roda no PC.

python simular.py                  só confere os cortes
python simular.py --graficos PNG   também desenha as curvas (precisa do matplotlib)
"""

import csv
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
APP = ROOT / "Core" / "App"
OUT = ROOT / "build" / "simulacao"    # fora do git
SOURCES = ("Adc/adc_manager.c", "app_data.c", "Config/pdm_config.c", "Saidas/output_control.c",
           "Saidas/output_logic.c", "Saidas/output_protection.c", "Saidas/overcurrent.c", "Saidas/driver_cfg.c",
           "Vigia/heartbeat.c")

# arquivo, título, limite em A, máximo que o ADC mede em A, topo do eixo
CHARTS = (
    ("ventoinha_soft_start", "Ventoinha liga com soft start", 10, 11.7, 55),
    ("ventoinha_soft_start_500ms", "A mesma, tolerando só 500 ms de partida", 10, 11.7, 55),
    ("ventoinha_travada", "Ventoinha trava aos 3 s", 10, 11.7, 55),
    ("ventoinha_sobrecarga", "Ventoinha ficando pesada aos poucos", 10, 11.7, 55),
    ("bomba_agua_curto", "Curto na bomba de água aos 2 s", 20, 91, 110),
    ("combustivel_travada", "Bomba de combustível trava de 2 a 6 s", 6, 11.7, 22),
)


def draw(path):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    plt.rcParams.update({"font.size": 10, "text.color": "#191919", "axes.edgecolor": "#cccccc",
                         "xtick.color": "#666666", "ytick.color": "#666666", "axes.labelcolor": "#666666"})
    fig, axes = plt.subplots(3, 2, figsize=(12, 10.5))
    for ax, (name, title, limit, full, top) in zip(axes.flat, CHARTS):
        with open(OUT / f"{name}.csv", encoding="ascii") as f:
            rows = list(csv.DictReader(f))
        t = [float(r["s"]) for r in rows]
        cut = [int(r["state"]) >= 3 for r in rows]
        ax.fill_between(t, 0, top, where=cut, step="pre", color="#e8e8e8", linewidth=0, label="saída cortada")
        ax.plot(t, [float(r["amps"]) for r in rows], color="#257de0", linewidth=2, label="corrente simulada")
        ax.axhline(limit, color="#191919", linewidth=1.2, linestyle="--", label="limite")
        ax.axhline(full, color="#8a8a8a", linewidth=1.2, linestyle=":", label="máximo que o ADC mede")
        ax.set_title(title, loc="left", fontweight="bold", fontsize=11)
        ax.set(xlim=(0, t[-1]), ylim=(0, top), xlabel="segundos", ylabel="A")
        ax.spines[["top", "right"]].set_visible(False)
    handles, labels = axes.flat[0].get_legend_handles_labels()
    fallback = dict(zip(labels, handles))
    fig.legend(fallback.values(), fallback.keys(), loc="upper center", ncol=4, frameon=False,
               bbox_to_anchor=(0.5, 0.955))
    fig.suptitle("Curvas simuladas: motores com valores inventados, firmware de verdade", y=0.985, fontsize=14)
    fig.tight_layout(rect=(0, 0, 1, 0.93))
    fig.savefig(path, dpi=110)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    exe = OUT / "simulacao.exe"
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", f"-I{HERE / 'hal_falso'}", f"-I{APP}",
                    f"-I{ROOT / 'Core' / 'Inc'}", str(HERE / "simulacao.c"), *(str(APP / s) for s in SOURCES),
                    "-lm", "-o", str(exe)], check=True)
    failed = subprocess.run([str(exe)], env={**os.environ, "SIM_CSV": str(OUT)}).returncode
    if len(sys.argv) == 3 and sys.argv[1] == "--graficos":
        draw(sys.argv[2])
    return failed


if __name__ == "__main__":
    sys.exit(main())
