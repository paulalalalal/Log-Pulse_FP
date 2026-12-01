#ifndef IPC_H
#define IPC_H

#include <semaphore.h>
#include <sys/types.h>
#include "metricas.h"

#define MAX_TRABAJADORES 32

typedef struct {
    sem_t semaforo;
    Metricas metricas;
    double segundos;
    int finalizado;
} MemoriaTrabajador;

typedef struct {
    MemoriaTrabajador trabajadores[MAX_TRABAJADORES];
} MemoriaCompartida;

typedef struct {
    pid_t pid;
    int trabajador;
    int estado;
} MensajeEstado;

enum {
    ESTADO_INICIO = 1,
    ESTADO_FIN,
    ESTADO_ERROR
};

MemoriaCompartida *crear_memoria(
    const char *nombre,
    int cantidad
);

void liberar_memoria(
    MemoriaCompartida *memoria,
    const char *nombre,
    int cantidad
);

int publicar_metricas(
    MemoriaTrabajador *trabajador,
    const Metricas *metricas,
    double segundos,
    int finalizado
);

int enviar_estado(
    int descriptor,
    int trabajador,
    int estado
);

#endif