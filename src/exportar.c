#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "exportar.h"

/* Tamano maximo del CSV en memoria: 3 tops x 10 filas x ~540 bytes en el peor
 * caso (URL de 256 caracteres con todas las comillas duplicadas) cabe de sobra. */
#define CAPACIDAD_CSV 32768

typedef struct {
    char datos[CAPACIDAD_CSV];
    size_t longitud;
    int desbordado;
} BufferCSV;

/* Agrega texto formateado al buffer; marca desborde en vez de escribir fuera. */
static void emitir(BufferCSV *b, const char *formato, ...) {
    if (b->desbordado) {
        return;
    }

    va_list args;
    va_start(args, formato);
    int n = vsnprintf(b->datos + b->longitud,
                      CAPACIDAD_CSV - b->longitud, formato, args);
    va_end(args);

    if (n < 0 || (size_t)n >= CAPACIDAD_CSV - b->longitud) {
        b->desbordado = 1;
        return;
    }
    b->longitud += (size_t)n;
}

/* Escribe un campo de texto entre comillas, duplicando las comillas internas
 * (regla de CSV: una URL puede contener comas o comillas). */
static void emitir_texto(BufferCSV *b, const char *texto) {
    emitir(b, "\"");
    for (const char *p = texto; *p != '\0'; p++) {
        if (*p == '"') {
            emitir(b, "\"\"");
        } else {
            emitir(b, "%c", *p);
        }
    }
    emitir(b, "\"");
}

/* ---- comparadores para ordenar los rankings (mayor a menor) ---- */

static int comparar_ips(const void *a, const void *b) {
    const MetricaIP *x = a;
    const MetricaIP *y = b;
    if (y->cantidad != x->cantidad) {
        return (y->cantidad > x->cantidad) - (y->cantidad < x->cantidad);
    }
    return strcmp(x->valor, y->valor); /* desempate estable por texto */
}

static int comparar_urls(const void *a, const void *b) {
    const MetricaURL *x = a;
    const MetricaURL *y = b;
    if (y->cantidad != x->cantidad) {
        return (y->cantidad > x->cantidad) - (y->cantidad < x->cantidad);
    }
    return strcmp(x->valor, y->valor);
}

static double promedio_url(const MetricaURL *u) {
    return u->registros_con_tiempo > 0
               ? u->tiempo_total / (double)u->registros_con_tiempo
               : 0.0;
}

static int comparar_lentas(const void *a, const void *b) {
    double x = promedio_url(a);
    double y = promedio_url(b);
    if (x != y) {
        return (y > x) - (y < x);
    }
    return strcmp(((const MetricaURL *)a)->valor,
                  ((const MetricaURL *)b)->valor);
}

/* Escribe todo el buffer con write(), reintentando ante escrituras parciales. */
static int escribir_todo(int fd, const char *datos, size_t longitud) {
    size_t hecho = 0;
    while (hecho < longitud) {
        ssize_t n = write(fd, datos + hecho, longitud - hecho);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        hecho += (size_t)n;
    }
    return 0;
}

int exportar_csv(const Metricas *m, double segundos, const char *ruta) {
    if (m == NULL || ruta == NULL) {
        errno = EINVAL;
        return -1;
    }

    BufferCSV *b = calloc(1, sizeof(BufferCSV));
    MetricaIP *ips = malloc(sizeof(MetricaIP) * MAX_ELEMENTOS);
    MetricaURL *urls = malloc(sizeof(MetricaURL) * MAX_ELEMENTOS);
    MetricaURL *lentas = malloc(sizeof(MetricaURL) * MAX_ELEMENTOS);

    if (!b || !ips || !urls || !lentas) {
        free(b); free(ips); free(urls); free(lentas);
        errno = ENOMEM;
        return -1;
    }

    double rps = segundos > 0.0 ? (double)m->total_registros / segundos : 0.0;
    double promedio = m->registros_con_tiempo > 0
                          ? m->tiempo_total / (double)m->registros_con_tiempo
                          : 0.0;

    emitir(b, "seccion,posicion,clave,valor\n");

    /* Resumen general */
    emitir(b, "resumen,,total_peticiones,%ld\n", m->total_registros);
    emitir(b, "resumen,,peticiones_por_segundo,%.2f\n", rps);
    emitir(b, "resumen,,lineas_mal_formadas,%ld\n", m->registros_invalidos);
    emitir(b, "resumen,,bytes_transferidos,%ld\n", m->bytes_totales);
    emitir(b, "resumen,,tiempo_respuesta_promedio_s,%.4f\n", promedio);
    emitir(b, "resumen,,segundos_transcurridos,%.3f\n", segundos);

    /* Distribucion de codigos HTTP */
    emitir(b, "codigos_http,,2xx,%ld\n", m->codigo_2xx);
    emitir(b, "codigos_http,,3xx,%ld\n", m->codigo_3xx);
    emitir(b, "codigos_http,,4xx,%ld\n", m->codigo_4xx);
    emitir(b, "codigos_http,,5xx,%ld\n", m->codigo_5xx);

    /* Top 10 IPs */
    memcpy(ips, m->ips, sizeof(MetricaIP) * (size_t)m->cantidad_ips);
    qsort(ips, (size_t)m->cantidad_ips, sizeof(MetricaIP), comparar_ips);
    for (int i = 0; i < m->cantidad_ips && i < TOP_N; i++) {
        emitir(b, "top_ip,%d,", i + 1);
        emitir_texto(b, ips[i].valor);
        emitir(b, ",%ld\n", ips[i].cantidad);
    }

    /* Top 10 URLs mas solicitadas */
    memcpy(urls, m->urls, sizeof(MetricaURL) * (size_t)m->cantidad_urls);
    qsort(urls, (size_t)m->cantidad_urls, sizeof(MetricaURL), comparar_urls);
    for (int i = 0; i < m->cantidad_urls && i < TOP_N; i++) {
        emitir(b, "top_url,%d,", i + 1);
        emitir_texto(b, urls[i].valor);
        emitir(b, ",%ld\n", urls[i].cantidad);
    }

    /* Top 10 URLs con mayor tiempo de respuesta promedio */
    int n_lentas = 0;
    for (int i = 0; i < m->cantidad_urls; i++) {
        if (m->urls[i].registros_con_tiempo > 0) {
            lentas[n_lentas++] = m->urls[i];
        }
    }
    qsort(lentas, (size_t)n_lentas, sizeof(MetricaURL), comparar_lentas);
    for (int i = 0; i < n_lentas && i < TOP_N; i++) {
        emitir(b, "top_url_lenta,%d,", i + 1);
        emitir_texto(b, lentas[i].valor);
        emitir(b, ",%.4f\n", promedio_url(&lentas[i]));
    }

    int resultado = -1;
    int guardado_errno = 0;

    if (b->desbordado) {
        guardado_errno = EOVERFLOW;
    } else {
        char temporal[4096];
        int n = snprintf(temporal, sizeof temporal, "%s.tmp", ruta);

        if (n < 0 || (size_t)n >= sizeof temporal) {
            guardado_errno = ENAMETOOLONG;
        } else {
            int fd = open(temporal, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd < 0) {
                guardado_errno = errno;
            } else {
                if (escribir_todo(fd, b->datos, b->longitud) == 0 &&
                    fsync(fd) == 0) {
                    resultado = 0;
                } else {
                    guardado_errno = errno;
                }
                if (close(fd) != 0 && resultado == 0) {
                    resultado = -1;
                    guardado_errno = errno;
                }
                if (resultado == 0 && rename(temporal, ruta) != 0) {
                    resultado = -1;
                    guardado_errno = errno;
                }
                if (resultado != 0) {
                    unlink(temporal);
                }
            }
        }
    }

    free(b);
    free(ips);
    free(urls);
    free(lentas);

    if (resultado != 0) {
        errno = guardado_errno;
    }
    return resultado;
}

void exportar_nombre_por_defecto(char *destino, size_t capacidad) {
    time_t ahora = time(NULL);
    struct tm fecha;
    localtime_r(&ahora, &fecha);
    strftime(destino, capacidad, "metricas_%Y%m%d_%H%M%S.csv", &fecha);
}
