#ifndef METRICAS_H
#define METRICAS_H

#include "parser.h"

#define MAX_ELEMENTOS 1000
#define MAX_IP 46
#define MAX_URL 256
#define TOP_N 10

typedef struct {
    char valor[MAX_IP];
    long cantidad;
} MetricaIP;

typedef struct {
    char valor[MAX_URL];
    long cantidad;
    double tiempo_total;
    long registros_con_tiempo;
} MetricaURL;

typedef struct {
    long total_registros;
    long registros_invalidos;

    long codigo_2xx;
    long codigo_3xx;
    long codigo_4xx;
    long codigo_5xx;

    long bytes_totales;

    double tiempo_total;
    long registros_con_tiempo;

    MetricaIP ips[MAX_ELEMENTOS];
    int cantidad_ips;

    MetricaURL urls[MAX_ELEMENTOS];
    int cantidad_urls;

} Metricas;

void inicializar_metricas(Metricas *metricas);

void actualizar_metricas(
    Metricas *metricas,
    const Registro *registro
);

void combinar_metricas(
    Metricas *destino,
    const Metricas *origen
);

#endif