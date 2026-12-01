#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <sys/wait.h>

#include "ipc.h"
#include "analizador.h"

#include <sys/select.h>

static volatile sig_atomic_t detener = 0;
static volatile sig_atomic_t cambio_hijo = 0;

typedef struct {
    pid_t pid;
    const char *archivo;
    int activo;
} Trabajador;

/* Manejo de señales del coordinador. */
static void manejar_senal(int senal) {
    if (senal == SIGCHLD) {
        cambio_hijo = 1;
    } else {
        detener = 1;
    }
}

/* Configuración de señales. */
static int configurar_senales(void) {
    struct sigaction accion = {0};

    accion.sa_handler = manejar_senal;
    sigemptyset(&accion.sa_mask);

    if (sigaction(SIGINT, &accion, NULL) == -1 ||
        sigaction(SIGTERM, &accion, NULL) == -1 ||
        sigaction(SIGCHLD, &accion, NULL) == -1) {
        return -1;
    }

    return 0;
}

/* Recibe los mensajes de los trabajadores. */
static int recibir_estados(int descriptor) {
MensajeEstado mensaje;
    ssize_t bytes;

    while (1) {
        bytes = read(
            descriptor,
            &mensaje,
            sizeof(mensaje)
        );

        if (bytes == -1 && errno == EINTR) {
            continue;
        }

        if (bytes == 0) {
    return 0;
}

    if (bytes != (ssize_t)sizeof(mensaje)) {
    return 1;
}

        const char *estado = "Desconocido";

        switch (mensaje.estado) {
            case ESTADO_INICIO:
                estado = "Iniciado";
                break;

            case ESTADO_FIN:
                estado = "Finalizado";
                break;

            case ESTADO_ERROR:
                estado = "Error";
                break;
        }

        printf(
            "[Coordinador] Trabajador %d, PID %d: %s\n",
            mensaje.trabajador + 1,
            mensaje.pid,
            estado
        );
    }
}

/* Consulta las métricas sin bloquear al coordinador. */
static void mostrar_metricas(
    MemoriaCompartida *memoria,
    Trabajador trabajadores[],
    int cantidad
) {
    static Metricas ultimas[MAX_TRABAJADORES];
    static double tiempos[MAX_TRABAJADORES];

    Metricas global;
    inicializar_metricas(&global);

    double segundos = 0.0;

    printf("\n--- METRICAS COMPARTIDAS ---\n");

    for (int i = 0; i < cantidad; i++) {

        MemoriaTrabajador *datos =
            &memoria->trabajadores[i];

        if (sem_trywait(&datos->semaforo) == 0) {

            ultimas[i] = datos->metricas;
            tiempos[i] = datos->segundos;

            sem_post(&datos->semaforo);

        } else {
            printf(
                "Trabajador %d: usando ultimas metricas\n",
                i + 1
            );
        }

        combinar_metricas(&global, &ultimas[i]);

        if (tiempos[i] > segundos) {
            segundos = tiempos[i];
        }

        printf(
            "PID %d | %s | Registros: %ld\n",
            trabajadores[i].pid,
            trabajadores[i].archivo,
            ultimas[i].total_registros
        );
    }

    printf("Total disponible: %ld\n",
        global.total_registros);

    printf("Invalidos: %ld\n",
        global.registros_invalidos);

    printf("Bytes transferidos: %ld\n",
        global.bytes_totales);

    printf("HTTP 2xx: %ld\n", global.codigo_2xx);
    printf("HTTP 3xx: %ld\n", global.codigo_3xx);
    printf("HTTP 4xx: %ld\n", global.codigo_4xx);
    printf("HTTP 5xx: %ld\n", global.codigo_5xx);

    if (segundos > 0.0) {
        printf(
            "Solicitudes por segundo: %.2f\n",
            global.total_registros / segundos
        );
    }

    if (global.registros_con_tiempo > 0) {
        printf(
            "Tiempo promedio de respuesta: %.4f\n",
            global.tiempo_total /
            global.registros_con_tiempo
        );
    }

    mostrar_resultados(&global);
}

/* Programa principal. */
int main(int argc, char *argv[]) {
    const char *archivos[MAX_TRABAJADORES];

    Trabajador trabajadores[MAX_TRABAJADORES] = {0};

    int cantidad = 0;
    int numero_hilos = 4;

    /* Lectura de argumentos. */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-t") == 0 &&
            i + 1 < argc) {

            char *fin;
            long valor = strtol(argv[++i], &fin, 10);

            if (*fin != '\0' ||
                valor < 1 || valor > 16) {

                fprintf(stderr,
                    "Cantidad de hilos invalida.\n");

                return 1;
            }

            numero_hilos = (int)valor;

        } else if (strcmp(argv[i], "-m") == 0 &&
                   i + 1 < argc) {

            if (strcmp(argv[++i], "lote") != 0) {
                fprintf(stderr,
                    "Solo se admite modo lote.\n");

                return 1;
            }

        } else if (argv[i][0] != '-' &&
                   cantidad < MAX_TRABAJADORES) {

            archivos[cantidad++] = argv[i];

        } else {
            fprintf(stderr, "Argumento incorrecto.\n");
            return 1;
        }
    }

    if (cantidad == 0) {
        printf(
            "Uso: %s [-m lote] [-t N] archivo1.log "
            "[archivo2.log ...]\n",
            argv[0]
        );

        return 1;
    }

    /* Configuración de señales. */
    if (configurar_senales() == -1) {
        perror("Error configurando senales");
        return 1;
    }

    sigset_t bloqueadas;
    sigset_t mascara_anterior;

sigemptyset(&bloqueadas);
sigaddset(&bloqueadas, SIGINT);
sigaddset(&bloqueadas, SIGTERM);
sigaddset(&bloqueadas, SIGCHLD);

if (sigprocmask(
    SIG_BLOCK,
    &bloqueadas,
    &mascara_anterior
) == -1) {
    perror("Error bloqueando senales");
    return 1;
}

    /* Creación de memoria compartida. */
    char nombre_memoria[64];

    snprintf(
        nombre_memoria,
        sizeof(nombre_memoria),
        "/logpulse_%d",
        getpid()
    );

    MemoriaCompartida *memoria =
        crear_memoria(nombre_memoria, cantidad);

    if (memoria == NULL) {
        return 1;
    }

    /* Creación de la tubería. */
    int tuberia[2];

    if (pipe(tuberia) == -1) {
        perror("Error creando tuberia");

        liberar_memoria(
            memoria,
            nombre_memoria,
            cantidad
        );

        return 1;
    }

    /* Lectura no bloqueante de la tubería. */
    int flags = fcntl(tuberia[0], F_GETFL);

    if (flags == -1 ||
        fcntl(tuberia[0], F_SETFL,
              flags | O_NONBLOCK) == -1) {

        perror("Error configurando tuberia");

        close(tuberia[0]);
        close(tuberia[1]);

        liberar_memoria(
            memoria,
            nombre_memoria,
            cantidad
        );

        return 1;
    }

    printf("[Coordinador] PID: %d\n", getpid());
    printf("Memoria compartida: %s\n", nombre_memoria);
    printf("Archivos: %d\n", cantidad);
    printf("Hilos por trabajador: %d\n", numero_hilos);

    fflush(stdout);

    int activos = 0;
    int creados = 0;
    int hubo_error = 0;

    /* Crear un proceso por cada archivo. */
    for (int i = 0; i < cantidad && !detener; i++) {
        pid_t pid = fork();

        if (pid == -1) {
            perror("Error en fork");
            detener = 1;
            hubo_error = 1;
            break;
        }

        if (pid == 0) {
            /* Proceso hijo. */
            close(tuberia[0]);

            enviar_estado(
                tuberia[1],
                i,
                ESTADO_INICIO
            );

            int resultado = ejecutar_trabajador(
                archivos[i],
                numero_hilos,
                &memoria->trabajadores[i]
            );

            enviar_estado(
                tuberia[1],
                i,
                resultado == 0 ?
                ESTADO_FIN : ESTADO_ERROR
            );

            close(tuberia[1]);

            fflush(stdout);
            fflush(stderr);

            _exit(resultado == 0 ? 0 : 1);
        }

        /* Proceso padre. */
        trabajadores[i].pid = pid;
        trabajadores[i].archivo = archivos[i];
        trabajadores[i].activo = 1;

        activos++;
        creados++;
    }

    close(tuberia[1]);

    int cierre_enviado = 0;
    int tuberia_abierta = 1;

    struct timespec ahora;
    struct timespec ultima_publicacion;
    struct timespec inicio_cierre = {0};

clock_gettime(CLOCK_MONOTONIC, &ultima_publicacion);

    /* Supervisión de los procesos hijos. */
    while (activos > 0) {
    if (tuberia_abierta) {
        tuberia_abierta = recibir_estados(tuberia[0]);
    }

        if (detener && !cierre_enviado) {
            printf("\nSolicitando cierre ordenado...\n");

            for (int i = 0; i < creados; i++) {
                if (trabajadores[i].activo) {
                    kill(trabajadores[i].pid, SIGTERM);
                }
            }

cierre_enviado = 1;
clock_gettime(CLOCK_MONOTONIC, &inicio_cierre);
        }

        /* Evita esperar indefinidamente durante el cierre. */
        clock_gettime(CLOCK_MONOTONIC, &ahora);

double tiempo_cierre =
    (ahora.tv_sec - inicio_cierre.tv_sec) +
    (ahora.tv_nsec - inicio_cierre.tv_nsec)
    / 1000000000.0;

if (cierre_enviado == 1 && tiempo_cierre >= 5.0) {
    cierre_enviado = 2;
            for (int i = 0; i < creados; i++) {
                if (trabajadores[i].activo) {
                    kill(trabajadores[i].pid, SIGKILL);
                }
            }
        }

        if (cambio_hijo) {
            cambio_hijo = 0;
        }

        int estado;
        pid_t terminado;

        /* Recoger hijos sin bloquear. */
        while ((terminado = waitpid(
            -1,
            &estado,
            WNOHANG
        )) > 0) {

            for (int i = 0; i < creados; i++) {
                if (trabajadores[i].pid == terminado &&
                    trabajadores[i].activo) {

                    trabajadores[i].activo = 0;
                    activos--;

                    if (WIFSIGNALED(estado)) {
                        printf(
                            "\nTrabajador %d termino "
                            "por senal %d\n",
                            terminado,
                            WTERMSIG(estado)
                        );

                        hubo_error = 1;

                    } else if (WIFEXITED(estado)) {
                        int codigo = WEXITSTATUS(estado);

                        printf(
                            "Trabajador %d termino "
                            "con codigo %d\n",
                            terminado,
                            codigo
                        );

                        if (codigo != 0) {
                            hubo_error = 1;
                        }
                    }

                    break;
                }
            }
        }

        if (terminado == -1 && errno == ECHILD) {
            activos = 0;
        }

    clock_gettime(CLOCK_MONOTONIC, &ahora);

double transcurrido =
    (ahora.tv_sec - ultima_publicacion.tv_sec) +
    (ahora.tv_nsec - ultima_publicacion.tv_nsec)
    / 1000000000.0;

if (transcurrido >= 1.0) {
    mostrar_metricas(
        memoria,
        trabajadores,
        creados
    );

    ultima_publicacion = ahora;
}

if (activos > 0) {
    fd_set lectura;

    FD_ZERO(&lectura);

    if (tuberia_abierta) {
        FD_SET(tuberia[0], &lectura);
    }

    struct timespec espera = {
        .tv_sec = 1,
        .tv_nsec = 0
    };

    int resultado = pselect(
        tuberia_abierta ? tuberia[0] + 1 : 0,
        tuberia_abierta ? &lectura : NULL,
        NULL,
        NULL,
        &espera,
        &mascara_anterior
    );

    if (resultado == -1 && errno != EINTR) {
        perror("Error en pselect");
        detener = 1;
        hubo_error = 1;
    }
}
}

    recibir_estados(tuberia[0]);

    mostrar_metricas(
        memoria,
        trabajadores,
        creados
    );

    close(tuberia[0]);

    liberar_memoria(
        memoria,
        nombre_memoria,
        cantidad
    );

    printf("\nRecursos compartidos liberados.\n");
    printf("Coordinador finalizado.\n");

    if (detener) {
        return 1;
    }

    return hubo_error ? 1 : 0;
}