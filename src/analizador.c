
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>

#include "parser.h"
#include "metricas.h"
#include "buffer.h"

static BufferCircular buffer;
static Metricas metricas;

static pthread_mutex_t mutex_metricas =
    PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    FILE *archivo;
    int numero_hilos;
    int error;
} DatosLector;

/* Hilo productor */
void *hilo_lector(void *argumento) {
    DatosLector *datos = argumento;

    ElementoBuffer elemento = {0};

    char *linea = NULL;
    size_t capacidad = 0;
    ssize_t longitud;

    while ((longitud = getline(
        &linea, &capacidad, datos->archivo)) != -1) {

        elemento.poison = 0;

        if (longitud >= MAX_LINEA) {
            elemento.linea[0] = '\0';
        } else {
            memcpy(elemento.linea, linea, longitud + 1);
        }

        insertar_buffer(&buffer, &elemento);
    }

    if (ferror(datos->archivo) || !feof(datos->archivo)) {
        datos->error = 1;
    }

    free(linea);

    /* Una poison pill por cada consumidor. */
    elemento.poison = 1;
    elemento.linea[0] = '\0';

    for (int i = 0; i < datos->numero_hilos; i++) {
        insertar_buffer(&buffer, &elemento);
    }

    return NULL;
}

/* Hilos consumidores */
void *hilo_parseador(void *argumento) {
    (void)argumento;

    ElementoBuffer elemento;
    Registro registro;

    while (1) {
        extraer_buffer(&buffer, &elemento);

        if (elemento.poison) {
            break;
        }

        int valido = parsear_linea(
            elemento.linea, &registro
        );

        pthread_mutex_lock(&mutex_metricas);

        if (valido) {
            actualizar_metricas(&metricas, &registro);
        } else {
            metricas.registros_invalidos++;
        }

        pthread_mutex_unlock(&mutex_metricas);
    }

    return NULL;
}

/* Comparacion de IP por cantidad. */
int comparar_ips(const void *a, const void *b) {
    const MetricaIP *ip1 = a;
    const MetricaIP *ip2 = b;

    if (ip1->cantidad < ip2->cantidad) return 1;
    if (ip1->cantidad > ip2->cantidad) return -1;

    return strcmp(ip1->valor, ip2->valor);
}

/* Comparacion de URL por cantidad. */
int comparar_urls(const void *a, const void *b) {
    const MetricaURL *url1 = a;
    const MetricaURL *url2 = b;

    if (url1->cantidad < url2->cantidad) return 1;
    if (url1->cantidad > url2->cantidad) return -1;

    return strcmp(url1->valor, url2->valor);
}

/* Comparacion de tiempos promedio. */
int comparar_tiempos(const void *a, const void *b) {
    const MetricaURL *url1 = a;
    const MetricaURL *url2 = b;

    double promedio1 =
        url1->tiempo_total / url1->registros_con_tiempo;

    double promedio2 =
        url2->tiempo_total / url2->registros_con_tiempo;

    if (promedio1 < promedio2) return 1;
    if (promedio1 > promedio2) return -1;

    return strcmp(url1->valor, url2->valor);
}

void mostrar_resultados(double segundos, int hilos) {

    printf("\n========== RESULTADOS DE LOGPULSE ==========\n");

    printf("\n--- RESUMEN GENERAL ---\n");

    printf("Modo: lote\n");
    printf("Hilos parseadores: %d\n", hilos);

    printf("Registros validos: %ld\n",
        metricas.total_registros);

    printf("Registros invalidos: %ld\n",
        metricas.registros_invalidos);

    printf("Total de solicitudes: %ld\n",
        metricas.total_registros);

    printf("Tiempo de procesamiento: %.3f segundos\n",
        segundos);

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

    printf("Bytes transferidos: %ld\n",
        metricas.bytes_totales);

    if (metricas.registros_con_tiempo > 0) {
        printf("Tiempo promedio general: %.3f segundos\n",
            metricas.tiempo_total /
            metricas.registros_con_tiempo);
    }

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

    qsort(ips, metricas.cantidad_ips,
        sizeof(MetricaIP), comparar_ips);

    printf("\n--- TOP 10 IP CON MAS SOLICITUDES ---\n");

    for (int i = 0;
         i < metricas.cantidad_ips && i < TOP_N; i++) {

        printf("%d. %s - %ld solicitudes\n",
            i + 1, ips[i].valor, ips[i].cantidad);
    }

    qsort(urls, metricas.cantidad_urls,
        sizeof(MetricaURL), comparar_urls);

    printf("\n--- TOP 10 URL MAS SOLICITADAS ---\n");

    for (int i = 0;
         i < metricas.cantidad_urls && i < TOP_N; i++) {

        printf("%d. %s - %ld solicitudes\n",
            i + 1, urls[i].valor, urls[i].cantidad);
    }

    qsort(urls_lentas, cantidad_lentas,
        sizeof(MetricaURL), comparar_tiempos);

    printf("\n--- TOP 10 URL MAS LENTAS ---\n");

    for (int i = 0;
         i < cantidad_lentas && i < TOP_N; i++) {

        double promedio =
            urls_lentas[i].tiempo_total /
            urls_lentas[i].registros_con_tiempo;

        printf("%d. %s - %.3f segundos\n",
            i + 1, urls_lentas[i].valor, promedio);
    }

    printf("\nTodos los hilos finalizaron correctamente.\n");
    printf("============================================\n");
}

int main(int argc, char *argv[]) {

    char *nombre_archivo = NULL;
    int numero_hilos = 4;

    for (int i = 1; i < argc; i++) {

        if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
            char *fin;
            long valor = strtol(argv[++i], &fin, 10);

            if (*fin != '\0' || valor < 1 || valor > 16) {
                fprintf(stderr, "Cantidad de hilos invalida.\n");
                return 1;
            }

            numero_hilos = (int)valor;

        } else if (strcmp(argv[i], "-m") == 0 &&
                   i + 1 < argc) {

            if (strcmp(argv[++i], "lote") != 0) {
                fprintf(stderr, "Solo se admite modo lote.\n");
                return 1;
            }

        } else if (argv[i][0] != '-' &&
                   nombre_archivo == NULL) {

            nombre_archivo = argv[i];

        } else {
            fprintf(stderr, "Argumento incorrecto.\n");
            return 1;
        }
    }

    if (nombre_archivo == NULL) {
        printf("Uso: %s [-m lote] [-t N] archivo.log\n",
            argv[0]);

        return 1;
    }

    FILE *archivo = fopen(nombre_archivo, "r");

    if (archivo == NULL) {
        perror("Error al abrir archivo");
        return 1;
    }

    inicializar_metricas(&metricas);
    inicializar_buffer(&buffer);

    pthread_t lector;
    pthread_t parseadores[16];

    DatosLector datos = {
        .archivo = archivo,
        .numero_hilos = numero_hilos,
        .error = 0
    };

    struct timespec inicio, fin;

    clock_gettime(CLOCK_MONOTONIC, &inicio);

    int creados = 0;

    for (int i = 0; i < numero_hilos; i++) {

        if (pthread_create(
            &parseadores[i],
            NULL,
            hilo_parseador,
            NULL) != 0) {

            fprintf(stderr, "Error creando parseador.\n");
            break;
        }

        creados++;
    }

    int lector_creado = 0;

    if (creados == numero_hilos) {

        if (pthread_create(
            &lector,
            NULL,
            hilo_lector,
            &datos) == 0) {

            lector_creado = 1;
            pthread_join(lector, NULL);

        } else {
            fprintf(stderr, "Error creando hilo lector.\n");
        }
    }

    /* Finalizacion si no fue posible crear el lector. */
    if (!lector_creado) {

        ElementoBuffer poison = {0};
        poison.poison = 1;

        for (int i = 0; i < creados; i++) {
            insertar_buffer(&buffer, &poison);
        }
    }

    for (int i = 0; i < creados; i++) {
        pthread_join(parseadores[i], NULL);
    }

    clock_gettime(CLOCK_MONOTONIC, &fin);

    fclose(archivo);

    destruir_buffer(&buffer);
    pthread_mutex_destroy(&mutex_metricas);

    if (!lector_creado || datos.error) {
        fprintf(stderr, "Error durante el procesamiento.\n");
        return 1;
    }

    double segundos =
        (fin.tv_sec - inicio.tv_sec) +
        (fin.tv_nsec - inicio.tv_nsec) / 1000000000.0;

    mostrar_resultados(segundos, numero_hilos);

    return 0;
}
