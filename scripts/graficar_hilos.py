#!/usr/bin/env python3
"""Grafica resultados_hilos.csv: lineas por segundo segun el numero de hilos.

Uso: python3 scripts/graficar_hilos.py [resultados_hilos.csv] [salida.png]
Requiere matplotlib (Fedora: sudo dnf install python3-matplotlib).
"""
import csv
import statistics
import sys
from collections import defaultdict

entrada = sys.argv[1] if len(sys.argv) > 1 else "resultados_hilos.csv"
salida = sys.argv[2] if len(sys.argv) > 2 else "rendimiento_hilos.png"

datos = defaultdict(list)
nucleos = "?"
with open(entrada, newline="") as f:
    for fila in csv.DictReader(f):
        datos[int(fila["hilos"])].append(float(fila["lineas_por_segundo"]))
        nucleos = fila["nucleos"]

hilos = sorted(datos)
medianas = [statistics.median(datos[h]) for h in hilos]
minimos = [min(datos[h]) for h in hilos]
maximos = [max(datos[h]) for h in hilos]

try:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
except ImportError:
    sys.exit("Falta matplotlib: sudo dnf install python3-matplotlib "
             "(o: pip install matplotlib)")

fig, ax = plt.subplots(figsize=(7, 4.2))
ax.errorbar(hilos, medianas,
            yerr=[[m - lo for m, lo in zip(medianas, minimos)],
                  [hi - m for m, hi in zip(medianas, maximos)]],
            marker="o", capsize=4, linewidth=2, label="mediana (barras: minimo-maximo)")
for h, m in zip(hilos, medianas):
    ax.annotate(f"{m/1000:.0f} mil", (h, m), textcoords="offset points",
                xytext=(0, 9), ha="center", fontsize=9)

ax.set_xscale("log", base=2)
ax.set_xticks(hilos)
ax.set_xticklabels([str(h) for h in hilos])
ax.set_xlabel("Hilos parseadores por archivo")
ax.set_ylabel("Lineas por segundo")
ax.set_title(f"LogPulse: rendimiento segun hilos ({nucleos} nucleos)")
ax.set_ylim(0, max(maximos) * 1.25)
ax.grid(True, alpha=0.3)
ax.legend(loc="lower right")
fig.tight_layout()
fig.savefig(salida, dpi=150)
print(f"Grafica guardada en {salida}")
