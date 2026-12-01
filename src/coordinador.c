#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <time.h>
#include <sys/wait.h>

#include "ipc.h"
#include "analizador.h"
#include "exportar.h"
#include "memoria.h"
#include "panel.h"

#include <sys/select.h>

static volatile sig_atomic_t detener = 0;
static volatile sig_atomic_t cambio_hijo = 0;

typedef struct {
    pid_t pid;
    const char *archivo;
    int activo;
    int terminacion;   /* 0 aun vivo, 1 normal, 2 error de salida, 3 por senal */
    int detalle;       /* codigo de salida o numero de senal */
    long registros;    /* ultimas lineas procesadas conocidas */
} Trabajador;

/* 1 si se muestra el panel ncurses; 0 si se imprime texto plano. */
static int usar_panel = 0;

/* Informa un evento: en el panel va al registro de eventos; en modo texto,
 * a la salida estandar (un printf rompería la pantalla de ncurses). */
static void evento(const char *formato, ...) {
    va_list args;
    va_start(args, formato);

    if (usar_panel) {
        char texto[160];
        vsnprintf(texto, sizeof texto, formato, args);
        panel_evento(texto);
    } else {
        vprintf(formato, args);
    }

    va_end(args);
}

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

        evento(
            "[Coordinador] Trabajador %d, PID %d: %s\n",
            mensaje.trabajador + 1,
            mensaje.pid,
            estado
        );
    }
}

/*
 * Consulta las métricas de todos los trabajadores sin bloquear al coordinador
 * y las combina en 'global'. Si un semáforo está ocupado, usa la última copia
 * buena. Con imprimir = 1 muestra el detalle por trabajador (modo texto).
 */
static void actualizar_metricas_globales(
    MemoriaCompartida *memoria,
    Trabajador trabajadores[],
    int cantidad,
    Metricas *global,
    double *segundos_salida,
    int imprimir
) {
    static Metricas ultimas[MAX_TRABAJADORES];
    static double tiempos[MAX_TRABAJADORES];

    inicializar_metricas(global);

    double segundos = 0.0;

    for (int i = 0; i < cantidad; i++) {

        MemoriaTrabajador *datos =
            &memoria->trabajadores[i];

        if (sem_trywait(&datos->semaforo) == 0) {

            ultimas[i] = datos->metricas;
            tiempos[i] = datos->segundos;

            sem_post(&datos->semaforo);

        } else if (imprimir) {
            printf(
                "Trabajador %d: usando ultimas metricas\n",
                i + 1
            );
        }

        combinar_metricas(global, &ultimas[i]);

        if (tiempos[i] > segundos) {
            segundos = tiempos[i];
        }

        trabajadores[i].registros = ultimas[i].total_registros;

        if (imprimir) {
            printf(
                "PID %d | %s | Registros: %ld\n",
                trabajadores[i].pid,
                trabajadores[i].archivo,
                ultimas[i].total_registros
            );
        }
    }

    *segundos_salida = segundos;
}

/* Consulta las métricas y las imprime en texto plano. */
static void mostrar_metricas(
    MemoriaCompartida *memoria,
    Trabajador trabajadores[],
    int cantidad
) {
    Metricas global;
    double segundos = 0.0;

    printf("\n--- METRICAS COMPARTIDAS ---\n");

    actualizar_metricas_globales(
        memoria, trabajadores, cantidad, &global, &segundos, 1
    );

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
    int modo_vivo = 0;
    int forzar_texto = 0;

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

            const char *modo = argv[++i];

            if (strcmp(modo, "lote") == 0) {
                modo_vivo = 0;
            } else if (strcmp(modo, "vivo") == 0) {
                modo_vivo = 1;
            } else {
                fprintf(stderr,
                    "Modo invalido: use lote o vivo.\n");

                return 1;
            }

        } else if (strcmp(argv[i], "--sin-panel") == 0) {

            forzar_texto = 1;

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
            "Uso: %s [-m lote|vivo] [-t N] [--sin-panel] archivo1.log "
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
sigaddset(&bloqueadas, SIGWINCH);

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
    printf("Modo: %s\n", modo_vivo ? "vivo" : "lote");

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
                &memoria->trabajadores[i],
                modo_vivo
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

    /* Panel ncurses: solo si hay una terminal; se inicia DESPUES de instalar
     * los manejadores de señales y de crear los hijos. */
    if (!forzar_texto && isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)) {
        usar_panel = panel_iniciar() == 0;
    }

    int cierre_enviado = 0;
    int tuberia_abierta = 1;
    int pausado = 0;
    int solicitud_salida = 0;      /* el usuario presionó q */
    int forzar_dibujo = 1;

    static Metricas global_panel;
    double segundos_panel = 0.0;
    double rps_actual = 0.0;
    long total_anterior = 0;
    struct timespec t_anterior;
    clock_gettime(CLOCK_MONOTONIC, &t_anterior);

    struct timespec ahora;
    struct timespec ultima_publicacion;
    struct timespec inicio_cierre = {0};

clock_gettime(CLOCK_MONOTONIC, &ultima_publicacion);

    /* Supervisión de los procesos hijos. */
    /* Con panel, el coordinador sigue vivo aunque terminen los trabajadores
     * (modo lote) hasta que el usuario salga con q o con una señal. */
    while (activos > 0 || (usar_panel && !detener)) {
    if (tuberia_abierta) {
        tuberia_abierta = recibir_estados(tuberia[0]);
    }

        if (detener && !cierre_enviado) {
            evento("\nSolicitando cierre ordenado...\n");

            for (int i = 0; i < creados; i++) {
                if (trabajadores[i].activo) {
                    /* Un trabajador pausado (SIGSTOP) no atiende SIGTERM
                     * hasta que se le reanude. */
                    kill(trabajadores[i].pid, SIGCONT);
                    kill(trabajadores[i].pid, SIGTERM);
                }
            }
            pausado = 0;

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
                        trabajadores[i].terminacion = 3;
                        trabajadores[i].detalle = WTERMSIG(estado);

                        evento(
                            "\nTrabajador %d termino "
                            "por senal %d\n",
                            terminado,
                            WTERMSIG(estado)
                        );

                        hubo_error = 1;

                    } else if (WIFEXITED(estado)) {
                        int codigo = WEXITSTATUS(estado);

                        trabajadores[i].terminacion =
                            codigo == 0 ? 1 : 2;
                        trabajadores[i].detalle = codigo;

                        evento(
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

/* El panel se refresca dos veces por segundo; el texto, una. */
double intervalo = usar_panel ? 0.5 : 1.0;

if (forzar_dibujo || transcurrido >= intervalo) {
    if (usar_panel) {
        actualizar_metricas_globales(
            memoria, trabajadores, creados,
            &global_panel, &segundos_panel, 0
        );

        /* Peticiones por segundo en ventanas de al menos 1 s. */
        double dt = (ahora.tv_sec - t_anterior.tv_sec) +
            (ahora.tv_nsec - t_anterior.tv_nsec) / 1000000000.0;
        if (dt >= 1.0) {
            rps_actual =
                (double)(global_panel.total_registros - total_anterior) / dt;
            total_anterior = global_panel.total_registros;
            t_anterior = ahora;
        }

        PanelTrabajador filas[MAX_TRABAJADORES];

        for (int i = 0; i < creados; i++) {
            MemoriaResidente rss = {0};

            filas[i].pid = trabajadores[i].pid;
            filas[i].archivo = trabajadores[i].archivo;
            filas[i].detalle = trabajadores[i].detalle;
            filas[i].registros = trabajadores[i].registros;
            filas[i].vmrss_kb = 0;

            if (trabajadores[i].activo) {
                filas[i].estado = pausado ? PANEL_TRAB_PAUSADO
                                          : PANEL_TRAB_ACTIVO;
                if (memoria_residente(trabajadores[i].pid, &rss) == 0) {
                    filas[i].vmrss_kb = rss.vmrss_kb;
                }
            } else if (trabajadores[i].terminacion == 3) {
                filas[i].estado = PANEL_TRAB_CAIDO;
            } else if (trabajadores[i].terminacion == 2) {
                filas[i].estado = PANEL_TRAB_ERROR;
            } else {
                filas[i].estado = PANEL_TRAB_FINALIZADO;
            }
        }

        MemoriaResidente rss_coordinador = {0};
        memoria_residente(0, &rss_coordinador);

        DatosPanel datos = {
            .metricas = &global_panel,
            .segundos = segundos_panel,
            .rps_actual = rps_actual,
            .rps_promedio = segundos_panel > 0.0
                ? (double)global_panel.total_registros / segundos_panel
                : 0.0,
            .modo_vivo = modo_vivo,
            .pausado = pausado,
            .finalizado = activos == 0,
            .pid_coordinador = getpid(),
            .vmrss_coordinador_kb = rss_coordinador.vmrss_kb,
            .trabajadores = filas,
            .cantidad_trabajadores = creados
        };

        panel_dibujar(&datos);

    } else {
        mostrar_metricas(
            memoria,
            trabajadores,
            creados
        );
    }

    ultima_publicacion = ahora;
    transcurrido = 0.0;
    forzar_dibujo = 0;
}

if (activos > 0 || usar_panel) {
    fd_set lectura;
    int maximo = -1;

    FD_ZERO(&lectura);

    if (tuberia_abierta) {
        FD_SET(tuberia[0], &lectura);
        maximo = tuberia[0];
    }

    /* Con panel también se espera el teclado, sin espera activa. */
    if (usar_panel) {
        FD_SET(STDIN_FILENO, &lectura);
        if (STDIN_FILENO > maximo) {
            maximo = STDIN_FILENO;
        }
    }

    double restante = usar_panel ? intervalo - transcurrido : 1.0;
    if (restante < 0.01) {
        restante = 0.01;
    }

    struct timespec espera = {
        .tv_sec = (time_t)restante,
        .tv_nsec = (long)((restante - (time_t)restante) * 1e9)
    };

    int resultado = pselect(
        maximo + 1,
        maximo >= 0 ? &lectura : NULL,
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

    /* Teclado no bloqueante (también tras SIGWINCH, que interrumpe pselect). */
    PanelTecla tecla;

    while (usar_panel &&
           (tecla = panel_leer_tecla()) != PANEL_TECLA_NINGUNA) {

        forzar_dibujo = 1;

        if (tecla == PANEL_TECLA_SALIR) {
            solicitud_salida = 1;
            detener = 1;

        } else if (tecla == PANEL_TECLA_PAUSA) {
            if (activos == 0 || cierre_enviado) {
                panel_mensaje("No hay trabajadores activos para pausar");
            } else {
                pausado = !pausado;

                for (int i = 0; i < creados; i++) {
                    if (trabajadores[i].activo) {
                        kill(trabajadores[i].pid,
                             pausado ? SIGSTOP : SIGCONT);
                    }
                }

                panel_mensaje(pausado
                    ? "Procesamiento PAUSADO (p para reanudar)"
                    : "Procesamiento reanudado");
            }

        } else if (tecla == PANEL_TECLA_EXPORTAR) {
            char nombre[64];
            char texto[160];

            actualizar_metricas_globales(
                memoria, trabajadores, creados,
                &global_panel, &segundos_panel, 0
            );

            exportar_nombre_por_defecto(nombre, sizeof nombre);

            if (exportar_csv(&global_panel, segundos_panel, nombre) == 0) {
                snprintf(texto, sizeof texto,
                         "CSV exportado: %s", nombre);
            } else {
                snprintf(texto, sizeof texto,
                         "Error exportando CSV: %s", strerror(errno));
            }

            panel_mensaje(texto);
        }
    }
}
}

    recibir_estados(tuberia[0]);

    /* Se restaura la terminal ANTES de imprimir: el resumen final en texto
     * queda en el historial de la consola. */
    if (usar_panel) {
        panel_cerrar();
        usar_panel = 0;
    }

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

    if (detener && !solicitud_salida) {
        return 1;
    }

    return hubo_error ? 1 : 0;
}