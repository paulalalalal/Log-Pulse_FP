#!/usr/bin/env bash
# Compara mmap() contra read() sobre el mismo archivo.
# Uso: scripts/medir_io.sh [archivo] [repeticiones]
#   archivo       por defecto logs/prueba.log
#   repeticiones  por defecto 5
# Salida: resultados_io.csv (todas las mediciones) y una tabla de medianas.
set -euo pipefail

# Formato numerico neutro: en sistemas en espanol el separador decimal es la coma
# y printf/awk rechazarian numeros como 302760.44.
export LC_ALL=C

ARCHIVO="${1:-logs/prueba.log}"
REPS="${2:-5}"
BIN="bin/bench_io"
SALIDA="resultados_io.csv"
MODOS=(read mmap mmap-sin-madvise)

[ -x "$BIN" ] || { echo "Falta $BIN: ejecute 'make' primero." >&2; exit 1; }
[ -f "$ARCHIVO" ] || { echo "No existe $ARCHIVO: ejecute 'make gen'." >&2; exit 1; }

echo "Maquina: $(nproc) nucleos, $(awk '/MemTotal/ {printf "%.1f GiB", $2/1048576}' /proc/meminfo) de RAM"
echo "Archivo: $ARCHIVO ($(du -h "$ARCHIVO" | cut -f1)), $REPS repeticiones por caso"

"$BIN" --encabezado > "$SALIDA"

# Se alternan los modos en cada ronda para que ninguno quede favorecido por el cache.
for cache in tibio frio; do
    flag=""; [ "$cache" = "frio" ] && flag="--frio"
    "$BIN" read "$ARCHIVO" > /dev/null   # calienta el cache antes de la ronda
    for ((i = 1; i <= REPS; i++)); do
        for modo in "${MODOS[@]}"; do
            "$BIN" "$modo" "$ARCHIVO" $flag >> "$SALIDA"
        done
    done
done

mediana() { sort -n | awk '{a[NR]=$1} END{print (NR%2)?a[(NR+1)/2]:(a[NR/2]+a[NR/2+1])/2}'; }

echo
printf "%-18s %-6s %9s %12s %12s %12s %12s\n" modo cache segundos "fallos_men" "fallos_may" "vmrss_kb" "rss_arch_kb"
for cache in tibio frio; do
    for modo in "${MODOS[@]}"; do
        fila() { awk -F, -v m="$modo" -v c="$cache" -v col="$1" '$1==m && $2==c {print $col}' "$SALIDA" | mediana; }
        printf "%-18s %-6s %9s %12s %12s %12s %12s\n" "$modo" "$cache" \
            "$(fila 3)" "$(fila 6)" "$(fila 7)" "$(fila 8)" "$(fila 11)"
    done
done
echo
echo "(valores = mediana de $REPS corridas; datos completos en $SALIDA)"
