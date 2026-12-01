
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>

#include "parser.h"
#include "metricas.h"
#include "buffer.h"
#include "lector.h"

#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <stdatomic.h>

#include "analizador.h"
#include "ipc.h"

static BufferCircular buffer;
static Metricas metricas;

/* Atomica (no solo volatile): la escribe el manejador de senales y la lee el
 * hilo lector. Un atomic_int es lock-free y seguro dentro de un manejador. */
static atomic_int detener_trabajador = 0;
static atomic_int finalizar_publicador = 0;

static pthread_mutex_t mutex_publicador =
    PTHREAD_MUTEX_INITIALIZER;

static pthread_cond_t condicion_publicador =
    PTHREAD_COND_INITIALIZER;

static pthread_mutex_t mutex_metricas =
    PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    LectorArchivo *lector;
    int numero_hilos;
    int error;
} DatosLector;

typedef struct {
    MemoriaTrabajador *memoria;
    struct timespec inicio;
    int error;
    } DatosPublicador;

static void manejar_senal_trabajador(int senal) {
    (void)senal;
    int errno_guardado = errno; /* un manejador debe preservar errno */

    detener_trabajador = 1;

    /* En modo vivo el lector duerme en poll(): la senal puede llegar a otro
     * hilo y no lo interrumpiria, asi que se le avisa por una tuberia. */
    lector_despertar();

    errno = errno_guardado;
}

/* Hilo productor */
void *hilo_lector(void *argumento) {
    DatosLector *datos = argumento;

    ElementoBuffer elemento = {0};

    const char *linea = NULL;
    size_t longitud = 0;
    int estado = 0;

    /* El lector (mmap o read) entrega cada linea con su '\n', como getline. */
    while (!detener_trabajador &&
           (estado = lector_siguiente(
                datos->lector, &linea, &longitud)) == 1) {

        elemento.poison = 0;

        if (longitud >= MAX_LINEA) {
            elemento.linea[0] = '\0';
        } else {
            memcpy(elemento.linea, linea, longitud);
            elemento.linea[longitud] = '\0';
        }

        insertar_buffer(&buffer, &elemento);
    }

    if (!detener_trabajador && estado < 0) {
        datos->error = 1;
    }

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

void *hilo_publicador(void *argumento) {
    DatosPublicador *datos = argumento;

    Metricas copia;
    struct timespec ahora;

    while (1) {
        int terminado = atomic_load(
            &finalizar_publicador
        );

        pthread_mutex_lock(&mutex_metricas);
        copia = metricas;
        pthread_mutex_unlock(&mutex_metricas);

        clock_gettime(CLOCK_MONOTONIC, &ahora);

        double segundos =
            (ahora.tv_sec - datos->inicio.tv_sec) +
            (ahora.tv_nsec - datos->inicio.tv_nsec)
            / 1000000000.0;

        if (publicar_metricas(
            datos->memoria,
            &copia,
            segundos,
            terminado
        ) == -1) {
            datos->error = 1;
            break;
        }

        if (terminado) {
            break;
        }

        struct timespec limite;

        clock_gettime(CLOCK_REALTIME, &limite);

        limite.tv_nsec += 500000000L;

        if (limite.tv_nsec >= 1000000000L) {
            limite.tv_sec++;
            limite.tv_nsec -= 1000000000L;
        }

        pthread_mutex_lock(&mutex_publicador);

        while (!atomic_load(&finalizar_publicador)) {
            int resultado = pthread_cond_timedwait(
                &condicion_publicador,
                &mutex_publicador,
                &limite
            );

            if (resultado == ETIMEDOUT) {
                break;
            }

            if (resultado != 0) {
                datos->error = 1;
                pthread_mutex_unlock(&mutex_publicador);
                return NULL;
            }
        }

        pthread_mutex_unlock(&mutex_publicador);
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

void mostrar_resultados(const Metricas *resumen) {

    MetricaIP ips[MAX_ELEMENTOS];
    MetricaURL urls[MAX_ELEMENTOS];
    MetricaURL urls_lentas[MAX_ELEMENTOS];

    memcpy(ips, resumen->ips,
        resumen->cantidad_ips * sizeof(MetricaIP));

    memcpy(urls, resumen->urls,
        resumen->cantidad_urls * sizeof(MetricaURL));

    int cantidad_lentas = 0;

    for (int i = 0; i < resumen->cantidad_urls; i++) {
        if (resumen->urls[i].registros_con_tiempo > 0) {
            urls_lentas[cantidad_lentas] = resumen->urls[i];
            cantidad_lentas++;
        }
    }

    qsort(ips, resumen->cantidad_ips,
        sizeof(MetricaIP), comparar_ips);

    printf("\n--- TOP 10 IP CON MAS SOLICITUDES ---\n");

    for (int i = 0;
         i < resumen->cantidad_ips && i < TOP_N; i++) {

        printf("%d. %s - %ld solicitudes\n",
            i + 1, ips[i].valor, ips[i].cantidad);
    }

    qsort(urls, resumen->cantidad_urls,
        sizeof(MetricaURL), comparar_urls);

    printf("\n--- TOP 10 URL MAS SOLICITADAS ---\n");

    for (int i = 0;
         i < resumen->cantidad_urls && i < TOP_N; i++) {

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

    printf("============================================\n");
}
    

int ejecutar_trabajador(
    const char *nombre_archivo,
    int numero_hilos,
    MemoriaTrabajador *memoria,
    int modo_vivo
) {
    detener_trabajador = 0;
    atomic_store(&finalizar_publicador, 0);

    struct sigaction accion = {0};

    accion.sa_handler = manejar_senal_trabajador;
    sigemptyset(&accion.sa_mask);

    if (sigaction(SIGINT, &accion, NULL) == -1 ||
        sigaction(SIGTERM, &accion, NULL) == -1) {
        perror("Error configurando senales");
        return 1;
    }
    sigset_t senales;

sigemptyset(&senales);
sigaddset(&senales, SIGINT);
sigaddset(&senales, SIGTERM);
sigaddset(&senales, SIGCHLD);

if (sigprocmask(SIG_UNBLOCK, &senales, NULL) == -1) {
    perror("Error desbloqueando senales");
    return 1;
}
    /* Modo lote: mmap() del archivo completo (modo vivo: ver abajo). Para comparar contra read()
     * se puede ejecutar con LOGPULSE_IO=read. */
    ModoLectura modo_lectura = LECTOR_MMAP;
    const char *modo_texto = modo_vivo ? NULL : getenv("LOGPULSE_IO");

    if (modo_vivo) {
        /* Modo vivo: inotify + read() sobre el archivo que otro proceso escribe. */
        modo_lectura = LECTOR_VIVO;
    }

    if (modo_texto != NULL &&
        lector_modo_desde_texto(modo_texto, &modo_lectura) != 0) {
        fprintf(stderr, "LOGPULSE_IO desconocido: %s (se usa mmap)\n",
                modo_texto);
        modo_lectura = LECTOR_MMAP;
    }

    LectorArchivo *fuente = lector_abrir(nombre_archivo, modo_lectura);

    if (fuente == NULL) {
        perror("Error al abrir archivo");
        return 1;
    }

    inicializar_metricas(&metricas);
    inicializar_buffer(&buffer);

    pthread_t lector;
    pthread_t publicador;
    pthread_t parseadores[16];

    DatosLector datos = {
        .lector = fuente,
        .numero_hilos = numero_hilos,
        .error = 0
    };

    struct timespec inicio;

    clock_gettime(CLOCK_MONOTONIC, &inicio);

    DatosPublicador datos_publicador = {
        .memoria = memoria,
        .inicio = inicio,
        .error = 0
    };

    int publicador_creado = 0;

    if (pthread_create(
        &publicador,
        NULL,
        hilo_publicador,
        &datos_publicador
    ) == 0) {
        publicador_creado = 1;
    } else {
        fprintf(stderr,
            "Error creando hilo publicador.\n");

        lector_cerrar(fuente);
        destruir_buffer(&buffer);
        pthread_mutex_destroy(&mutex_metricas);

        return 1;
    }

    int creados = 0;

    for (int i = 0; i < numero_hilos; i++) {
        if (pthread_create(
            &parseadores[i],
            NULL,
            hilo_parseador,
            NULL
        ) != 0) {
            fprintf(stderr,
                "Error creando parseador.\n");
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
            &datos
        ) == 0) {
            lector_creado = 1;

            pthread_join(lector, NULL);
        } else {
            fprintf(stderr,
                "Error creando hilo lector.\n");
        }
    }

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

pthread_mutex_lock(&mutex_publicador);

atomic_store(&finalizar_publicador, 1);

pthread_cond_signal(&condicion_publicador);

pthread_mutex_unlock(&mutex_publicador);

    if (publicador_creado) {
        pthread_join(publicador, NULL);
    }


    lector_cerrar(fuente);

    destruir_buffer(&buffer);
    pthread_mutex_destroy(&mutex_metricas);

    pthread_cond_destroy(&condicion_publicador);
    pthread_mutex_destroy(&mutex_publicador);

    if (!lector_creado ||
        datos.error ||
        datos_publicador.error) {

        fprintf(stderr,
            "Error durante el procesamiento.\n");

        return 1;
    }


    

    return 0;
}