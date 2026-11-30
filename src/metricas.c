
#include <string.h>
#include "metricas.h"

/* Registra o actualiza la cantidad de solicitudes de una IP. */
static void actualizar_ip(Metricas *metricas, const char *ip) {
    int i;

    for (i = 0; i < metricas->cantidad_ips; i++) {
        if (strcmp(metricas->ips[i].valor, ip) == 0) {
            metricas->ips[i].cantidad++;
            return;
        }
    }

    if (metricas->cantidad_ips < MAX_ELEMENTOS) {
        i = metricas->cantidad_ips;

        strcpy(metricas->ips[i].valor, ip);
        metricas->ips[i].cantidad = 1;

        metricas->cantidad_ips++;
    }
}

/* Registra o actualiza las estadísticas de una URL. */
static void actualizar_url(
    Metricas *metricas,
    const Registro *registro
) {
    int i;

    for (i = 0; i < metricas->cantidad_urls; i++) {
        if (strcmp(metricas->urls[i].valor, registro->url) == 0) {
            metricas->urls[i].cantidad++;

            if (registro->tiene_tiempo) {
                metricas->urls[i].tiempo_total +=
                    registro->tiempo_respuesta;

                metricas->urls[i].registros_con_tiempo++;
            }

            return;
        }
    }

    if (metricas->cantidad_urls < MAX_ELEMENTOS) {
        i = metricas->cantidad_urls;

        strcpy(metricas->urls[i].valor, registro->url);
        metricas->urls[i].cantidad = 1;
        metricas->urls[i].tiempo_total = 0.0;
        metricas->urls[i].registros_con_tiempo = 0;

        if (registro->tiene_tiempo) {
            metricas->urls[i].tiempo_total =
                registro->tiempo_respuesta;

            metricas->urls[i].registros_con_tiempo = 1;
        }

        metricas->cantidad_urls++;
    }
}

/* Inicializa todas las métricas. */
void inicializar_metricas(Metricas *metricas) {
    if (metricas == NULL) {
        return;
    }

    memset(metricas, 0, sizeof(Metricas));
}

/* Actualiza las estadísticas con un registro válido. */
void actualizar_metricas(
    Metricas *metricas,
    const Registro *registro
) {
    if (metricas == NULL || registro == NULL) {
        return;
    }

    metricas->total_registros++;

    /* Clasificación de códigos HTTP. */
    if (registro->estado >= 200 && registro->estado < 300) {
        metricas->codigo_2xx++;
    } else if (registro->estado >= 300 && registro->estado < 400) {
        metricas->codigo_3xx++;
    } else if (registro->estado >= 400 && registro->estado < 500) {
        metricas->codigo_4xx++;
    } else if (registro->estado >= 500 && registro->estado < 600) {
        metricas->codigo_5xx++;
    }

    /* Acumulación de bytes transferidos. */
    if (registro->bytes > 0) {
        metricas->bytes_totales += registro->bytes;
    }

    /* Tiempo de respuesta general. */
    if (registro->tiene_tiempo) {
        metricas->tiempo_total += registro->tiempo_respuesta;
        metricas->registros_con_tiempo++;
    }

    /* Estadísticas por IP y URL. */
    actualizar_ip(metricas, registro->ip);
    actualizar_url(metricas, registro);
}

