
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "parser.h"
#include "metricas.h"

/* Ordena las IP de mayor a menor cantidad de solicitudes. */
int comparar_ips(const void *a, const void *b) {
    const MetricaIP *ip1 = a;
    const MetricaIP *ip2 = b;

    if (ip1->cantidad < ip2->cantidad) return 1;
    if (ip1->cantidad > ip2->cantidad) return -1;
    return 0;
}

/* Ordena las URL de mayor a menor cantidad de solicitudes. */
int comparar_urls(const void *a, const void *b) {
    const MetricaURL *url1 = a;
    const MetricaURL *url2 = b;

    if (url1->cantidad < url2->cantidad) return 1;
    if (url1->cantidad > url2->cantidad) return -1;
    return 0;
}

/* Ordena las URL por mayor tiempo promedio de respuesta. */
int comparar_tiempos(const void *a, const void *b) {
    const MetricaURL *url1 = a;
    const MetricaURL *url2 = b;

    double promedio1 =
        url1->tiempo_total / url1->registros_con_tiempo;

    double promedio2 =
        url2->tiempo_total / url2->registros_con_tiempo;

    if (promedio1 < promedio2) return 1;
    if (promedio1 > promedio2) return -1;
    return 0;
}

int main(int argc, char *argv[]) {
    FILE *archivo;
    char linea[2048];

    Registro registro;
    Metricas metricas;

    long validos = 0;
    long invalidos = 0;

    struct timespec inicio, fin;
    double segundos;

    if (argc != 2) {
        printf("Uso: %s archivo.log\n", argv[0]);
        return 1;
    }

    archivo = fopen(argv[1], "r");

    if (archivo == NULL) {
        perror("Error al abrir el archivo");
        return 1;
    }

    inicializar_metricas(&metricas);

    clock_gettime(CLOCK_MONOTONIC, &inicio);

    /* Lee y analiza cada línea del archivo. */
    while (fgets(linea, sizeof(linea), archivo) != NULL) {
        if (parsear_linea(linea, &registro)) {
            actualizar_metricas(&metricas, &registro);
            validos++;
        } else {
            invalidos++;
        }
    }

    clock_gettime(CLOCK_MONOTONIC, &fin);

    fclose(archivo);

    segundos = (fin.tv_sec - inicio.tv_sec) +
        (fin.tv_nsec - inicio.tv_nsec) / 1000000000.0;

    printf("\n========== RESULTADOS DE LOGPULSE ==========\n");

    printf("\n--- RESUMEN GENERAL ---\n");
    printf("Registros validos: %ld\n", validos);
    printf("Registros invalidos: %ld\n", invalidos);
    printf("Total de solicitudes: %ld\n", metricas.total_registros);
    printf("Tiempo de procesamiento: %.3f segundos\n", segundos);

    if (segundos > 0) {
        printf("Solicitudes por segundo: %.2f\n",
            metricas.total_registros / segundos);
    }

    printf("\n--- CODIGOS HTTP ---\n");
    printf("2xx: %ld\n", metricas.codigo_2xx);
    printf("3xx: %ld\n", metricas.codigo_3xx);
    printf("4xx: %ld\n", metricas.codigo_4xx);
    printf("5xx: %ld\n", metricas.codigo_5xx);

    printf("\n--- TRANSFERENCIA DE DATOS ---\n");
    printf("Bytes transferidos: %ld\n", metricas.bytes_totales);

    if (metricas.registros_con_tiempo > 0) {
        printf("Tiempo promedio general: %.3f segundos\n",
            metricas.tiempo_total /
            metricas.registros_con_tiempo);
    }

    /* Copias para ordenar sin alterar las métricas originales. */
    MetricaIP ips[MAX_ELEMENTOS];
    MetricaURL urls[MAX_ELEMENTOS];
    MetricaURL urls_lentas[MAX_ELEMENTOS];

    memcpy(ips, metricas.ips,
        metricas.cantidad_ips * sizeof(MetricaIP));

    memcpy(urls, metricas.urls,
        metricas.cantidad_urls * sizeof(MetricaURL));

    int cantidad_lentas = 0;

    for (int i = 0; i < metricas.cantidad_urls; i++) {
        if (metricas.urls[i].registros_con_tiempo > 0) {
            urls_lentas[cantidad_lentas] = metricas.urls[i];
            cantidad_lentas++;
        }
    }

    /* TOP 10 IP. */
    qsort(ips, metricas.cantidad_ips,
        sizeof(MetricaIP), comparar_ips);

    printf("\n--- TOP 10 IP CON MAS SOLICITUDES ---\n");

    for (int i = 0; i < metricas.cantidad_ips && i < TOP_N; i++) {
        printf("%d. %s - %ld solicitudes\n",
            i + 1, ips[i].valor, ips[i].cantidad);
    }

    /* TOP 10 URL más solicitadas. */
    qsort(urls, metricas.cantidad_urls,
        sizeof(MetricaURL), comparar_urls);

    printf("\n--- TOP 10 URL MAS SOLICITADAS ---\n");

    for (int i = 0; i < metricas.cantidad_urls && i < TOP_N; i++) {
        printf("%d. %s - %ld solicitudes\n",
            i + 1, urls[i].valor, urls[i].cantidad);
    }

    /* TOP 10 URL con mayor tiempo promedio. */
    qsort(urls_lentas, cantidad_lentas,
        sizeof(MetricaURL), comparar_tiempos);

    printf("\n--- TOP 10 URL MAS LENTAS ---\n");

    for (int i = 0; i < cantidad_lentas && i < TOP_N; i++) {
        double promedio =
            urls_lentas[i].tiempo_total /
            urls_lentas[i].registros_con_tiempo;

        printf("%d. %s - %.3f segundos\n",
            i + 1, urls_lentas[i].valor, promedio);
    }

    printf("\n============================================\n");

    return 0;
}

