#!/usr/bin/env bash
# Mide el rendimiento (lineas por segundo) variando el numero de hilos parseadores.
# Uso: scripts/medir_hilos.sh [archivo] [repeticiones]
#   archivo       por defecto logs/prueba.log
#   repeticiones  por defecto 5
# Salida: resultados_hilos.csv  (una fila por corrida) y una tabla de medianas.
set -euo pipefail

# Formato numerico neutro: en sistemas en espanol el separador decimal es la coma
# y printf/awk rechazarian numeros como 302760.44.
export LC_ALL=C

ARCHIVO="${1:-logs/prueba.log}"
REPS="${2:-5}"
BIN="bin/analizador"
SALIDA="resultados_hilos.csv"
HILOS=(1 2 4 8)

[ -x "$BIN" ] || { echo "Falta $BIN: ejecute 'make' primero." >&2; exit 1; }
[ -f "$ARCHIVO" ] || { echo "No existe $ARCHIVO: ejecute 'make gen'." >&2; exit 1; }

NUCLEOS=$(nproc)
LINEAS=$(wc -l < "$ARCHIVO")
echo "Maquina: $NUCLEOS nucleos, $(awk '/MemTotal/ {printf "%.1f GiB", $2/1048576}' /proc/meminfo) de RAM"
echo "Archivo: $ARCHIVO ($LINEAS lineas), $REPS repeticiones por cada cantidad de hilos"

echo "hilos,corrida,lineas_por_segundo,total_procesado,nucleos" > "$SALIDA"

# Calentamiento: deja el archivo en el cache de paginas para que todas
# las corridas partan de las mismas condiciones.
"$BIN" --sin-panel -t 4 "$ARCHIVO" > /dev/null 2>&1 || true

# Se alternan las cantidades de hilos en cada ronda, para que ninguna quede
# favorecida por el estado de la maquina (temperatura, otros procesos).
for ((r = 1; r <= REPS; r++)); do
    for h in "${HILOS[@]}"; do
        salida=$("$BIN" --sin-panel -t "$h" "$ARCHIVO" 2>&1)
        # Ultimo bloque de metricas del coordinador (el final).
        lps=$(printf '%s\n' "$salida" | awk '/Solicitudes por segundo:/ {v=$NF} END {print v}')
        total=$(printf '%s\n' "$salida" | awk '/Total disponible:/ {v=$NF} END {print v}')
        if [ -z "$lps" ] || [ "$total" != "$LINEAS" ]; then
            echo "ERROR: corrida invalida con $h hilos (total=$total, esperado=$LINEAS)" >&2
            exit 1
        fi
        echo "$h,$r,$lps,$total,$NUCLEOS" >> "$SALIDA"
        printf '  ronda %d/%d, %2d hilos: %12.0f lineas/s\n' "$r" "$REPS" "$h" "$lps"
    done
done

mediana() { sort -n | awk '{a[NR]=$1} END{print (NR%2)?a[(NR+1)/2]:(a[NR/2]+a[NR/2+1])/2}'; }

echo
printf "%-7s %16s %12s\n" hilos "lineas/s (mediana)" "vs 1 hilo"
base=""
for h in "${HILOS[@]}"; do
    m=$(awk -F, -v h="$h" '$1==h {print $3}' "$SALIDA" | mediana)
    [ -z "$base" ] && base="$m"
    printf "%-7s %16.0f %11.2fx\n" "$h" "$m" "$(awk -v a="$m" -v b="$base" 'BEGIN{print a/b}')"
done
echo
echo "Datos completos en $SALIDA. Para la grafica: python3 scripts/graficar_hilos.py"
