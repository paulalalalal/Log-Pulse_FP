
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <locale.h>

#define ARCHIVO_PREDETERMINADO "logs/access.log"
#define INTERVALO_ROTACION 5

/* Esta variable indica cuándo debemos detener el programa. */
static volatile sig_atomic_t detener = 0;

/* Captura Ctrl+C para finalizar ordenadamente. */
void manejar_senal(int senal) {
    (void)senal;
    detener = 1;
}

/* Convierte un texto numérico en un número entero. */
unsigned long convertir_numero(const char *texto) {
    char *fin;
    errno = 0;

    unsigned long numero = strtoul(texto, &fin, 10);

    if (errno != 0 || *texto == '\0' || *fin != '\0') {
        fprintf(stderr, "Error: valor numerico invalido: %s\n", texto);
        exit(EXIT_FAILURE);
    }

    return numero;
}

/* Genera una dirección IP ficticia. */
void generar_ip(char *ip, size_t tamano) {
    snprintf(ip, tamano, "192.168.%d.%d",
             rand() % 256, rand() % 256);
}

/* Escribe un registro con formato combinado de Apache/Nginx. */
void generar_registro(FILE *archivo) {
    const char *metodos[] = {"GET", "POST", "PUT", "DELETE"};
    const char *urls[] = {
        "/",
        "/api/usuarios",
        "/api/productos",
        "/api/notas?id=42",
        "/login",
        "/dashboard",
        "/api/reportes"
    };
    const char *agentes[] = {
        "Mozilla/5.0",
        "Chrome/130.0",
        "Firefox/132.0",
        "Safari/17.0"
    };
    int codigos[] = {200, 200, 201, 301, 400, 404, 500};

    char ip[32];
    char fecha[64];
    char peticion[256];

    time_t ahora = time(NULL);
    struct tm tiempo_local;

    localtime_r(&ahora, &tiempo_local);

    strftime(fecha, sizeof(fecha),
             "%d/%b/%Y:%H:%M:%S %z", &tiempo_local);

    generar_ip(ip, sizeof(ip));

    const char *metodo = metodos[rand() % 4];
    const char *url = urls[rand() % 7];
    const char *agente = agentes[rand() % 4];

    snprintf(peticion, sizeof(peticion),
             "%s %s HTTP/1.1", metodo, url);

    int codigo = codigos[rand() % 7];
    int bytes = rand() % 5000 + 100;
    double respuesta = (rand() % 1000 + 1) / 1000.0;

    fprintf(archivo,
            "%s - - [%s] \"%s\" %d %d \"-\" \"%s\" %.3f\n",
            ip, fecha, peticion, codigo, bytes, agente, respuesta);
}

/* Cambia el archivo actual por uno nuevo. */

int rotar_archivo(FILE **archivo, const char *ruta) {
char ruta_rotada[1024];    
unsigned long numero = 1;

    /* Busca un nombre de archivo que todavía no exista. */
    do {
        int resultado = snprintf(ruta_rotada, sizeof(ruta_rotada),
                                 "%s.%lu", ruta, numero);

        if (resultado < 0 || resultado >= (int)sizeof(ruta_rotada)) {
            fprintf(stderr, "Error: la ruta es demasiado larga.\n");
            return -1;
        }

        numero++;
    } while (access(ruta_rotada, F_OK) == 0);

    /* Guarda los registros pendientes y cierra el archivo actual. */
    if (fflush(*archivo) != 0) {
        perror("Error al guardar el archivo");
        return -1;
    }

    if (fclose(*archivo) != 0) {
        perror("Error al cerrar el archivo");
        *archivo = NULL;
        return -1;
    }

    *archivo = NULL;

    /* Renombra el archivo actual para conservarlo. */
    if (rename(ruta, ruta_rotada) != 0) {
        perror("Error al rotar el archivo");
        *archivo = fopen(ruta, "a");
        return (*archivo == NULL) ? -1 : 0;
    }

    /* Crea un archivo nuevo para continuar escribiendo. */
    *archivo = fopen(ruta, "w");

    if (*archivo == NULL) {
        perror("Error al crear el nuevo archivo");
        return -1;
    }

    printf("Archivo rotado: %s\n", ruta_rotada);
    return 0;
}


int main(int argc, char *argv[]) {
    unsigned long tasa = 10;
    unsigned long cantidad = 0;
    int rotar = 0;
    const char *ruta = ARCHIVO_PREDETERMINADO;

    /* Configura los nombres de los meses en inglés. */
    setlocale(LC_TIME, "C");

    /* Lee las opciones recibidas por la terminal. */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-r") == 0 && i + 1 < argc) {
            tasa = convertir_numero(argv[++i]);

            if (tasa > 1000000000UL) {
                fprintf(stderr, "Error: la tasa es demasiado alta.\n");
                return EXIT_FAILURE;
            }
        } else if (strcmp(argv[i], "-n") == 0 && i + 1 < argc) {
            cantidad = convertir_numero(argv[++i]);
        } else if (strcmp(argv[i], "--rotar") == 0) {
            rotar = 1;
        } else if (argv[i][0] != '-') {
            ruta = argv[i];
        } else {
            fprintf(stderr, "Uso: %s [-r tasa] [-n cantidad] [--rotar] [archivo]\n",
                    argv[0]);
            return EXIT_FAILURE;
        }
    }

    /* Inicializa los números aleatorios. */
    srand((unsigned int)time(NULL));

    /* Registra el manejo de Ctrl+C. */
    signal(SIGINT, manejar_senal);
    signal(SIGTERM, manejar_senal);

    /* Abre el archivo donde se guardarán los registros. */
    FILE *archivo = fopen(ruta, "w");

    if (archivo == NULL) {
        perror("No se pudo abrir el archivo");
        return EXIT_FAILURE;
    }

    printf("Generando registros en: %s\n", ruta);
    printf("Tasa: %lu registros por segundo\n", tasa);

    if (rotar) {
        printf("Rotacion activada: cada %d segundos\n",
               INTERVALO_ROTACION);
    }

    unsigned long generados = 0;
    time_t proxima_rotacion = time(NULL) + INTERVALO_ROTACION;

    /* Genera registros hasta alcanzar la cantidad o recibir una señal. */
    while (!detener && (cantidad == 0 || generados < cantidad)) {
        generar_registro(archivo);
        generados++;

        /* En modo continuo cada registro debe verse de inmediato en el archivo
         * (si no, stdio los acumula en bloques y logpulse -m vivo los recibe
         * tarde y por rafagas). */
        if (tasa > 0) {
            fflush(archivo);
        }

        /* Comprueba si llegó el momento de rotar el archivo. */
        if (rotar && time(NULL) >= proxima_rotacion) {
            if (rotar_archivo(&archivo, ruta) != 0) {
                return EXIT_FAILURE;
            }

            proxima_rotacion = time(NULL) + INTERVALO_ROTACION;
        }

        /* Espera el tiempo necesario para respetar la tasa. */
        if (tasa > 0) {
            unsigned long nanosegundos = 1000000000UL / tasa;

            struct timespec espera;
            espera.tv_sec = nanosegundos / 1000000000UL;
            espera.tv_nsec = nanosegundos % 1000000000UL;

            while (nanosleep(&espera, &espera) == -1 &&
                   errno == EINTR && !detener) {
                /* Continúa esperando si la pausa fue interrumpida. */
            }
        }
    }

    /* Guarda los registros pendientes y cierra el archivo. */
    if (archivo != NULL) {
        fclose(archivo);
    }

    printf("\nGeneracion finalizada.\n");
    printf("Total de registros generados: %lu\n", generados);

    return EXIT_SUCCESS;
}

