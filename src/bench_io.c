/*
 * bench_io - mide la lectura de un archivo con mmap() o con read().
 *
 * Uso: bench_io <mmap|mmap-sin-madvise|read> <archivo> [--frio]
 *      bench_io --encabezado
 *
 * Imprime UNA linea CSV:
 *   modo,cache,segundos,lineas,bytes,fallos_menores,fallos_mayores,
 *   vmrss_kb,vmhwm_kb,rss_anon_kb,rss_archivo_kb
 *
 * --frio: antes de leer pide al kernel descartar el archivo del cache de
 *         paginas (posix_fadvise DONTNEED); asi se miden fallos MAYORES.
 *
 * Solo hace E/S (cuenta lineas y bytes); no parsea. Cada medicion es un
 * proceso nuevo, para que los fallos de pagina y la memoria no se mezclen.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "lector.h"
#include "memoria.h"

static const char *ENCABEZADO =
    "modo,cache,segundos,lineas,bytes,fallos_menores,fallos_mayores,"
    "vmrss_kb,vmhwm_kb,rss_anon_kb,rss_archivo_kb";

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "--encabezado") == 0) {
        puts(ENCABEZADO);
        return 0;
    }

    if (argc < 3 || argc > 4) {
        fprintf(stderr,
                "Uso: %s <mmap|mmap-sin-madvise|read> <archivo> [--frio]\n"
                "     %s --encabezado\n", argv[0], argv[0]);
        return 2;
    }

    ModoLectura modo;
    if (lector_modo_desde_texto(argv[1], &modo) != 0) {
        fprintf(stderr, "Modo desconocido: %s\n", argv[1]);
        return 2;
    }

    int frio = argc == 4 && strcmp(argv[3], "--frio") == 0;
    if (argc == 4 && !frio) {
        fprintf(stderr, "Opcion desconocida: %s\n", argv[3]);
        return 2;
    }

    LectorArchivo *lector = lector_abrir(argv[2], modo);
    if (lector == NULL) {
        perror("No se pudo abrir el archivo");
        return 1;
    }

    if (frio) {
        lector_descartar_cache(lector);
    }

    long menores0 = 0, mayores0 = 0;
    memoria_fallos(&menores0, &mayores0);

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);

    long lineas = 0;
    unsigned long long bytes = 0;
    const char *linea;
    size_t longitud;
    int r;

    while ((r = lector_siguiente(lector, &linea, &longitud)) == 1) {
        lineas++;
        bytes += longitud;
    }

    clock_gettime(CLOCK_MONOTONIC, &t1);

    if (r < 0) {
        perror("Error leyendo");
        lector_cerrar(lector);
        return 1;
    }

    long menores1 = 0, mayores1 = 0;
    memoria_fallos(&menores1, &mayores1);

    /* La memoria se mide ANTES de cerrar, con el mapa aun vivo. */
    MemoriaResidente mem;
    memoria_residente(0, &mem);

    double segundos = (double)(t1.tv_sec - t0.tv_sec) +
                      (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;

    printf("%s,%s,%.4f,%ld,%llu,%ld,%ld,%ld,%ld,%ld,%ld\n",
           argv[1], frio ? "frio" : "tibio", segundos, lineas, bytes,
           menores1 - menores0, mayores1 - mayores0,
           mem.vmrss_kb, mem.vmhwm_kb, mem.anon_kb, mem.archivo_kb);

    lector_cerrar(lector);
    return 0;
}
