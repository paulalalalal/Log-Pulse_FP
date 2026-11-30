
#ifndef BUFFER_H
#define BUFFER_H

#include <pthread.h>

#define CAPACIDAD_BUFFER 1024
#define MAX_LINEA 2048

typedef struct {
    char linea[MAX_LINEA];
    int poison;
} ElementoBuffer;

typedef struct {
    ElementoBuffer elementos[CAPACIDAD_BUFFER];

    int inicio;
    int fin;
    int cantidad;

    pthread_mutex_t mutex;
    pthread_cond_t no_vacio;
    pthread_cond_t no_lleno;
} BufferCircular;

void inicializar_buffer(BufferCircular *buffer);

void insertar_buffer(
    BufferCircular *buffer,
    const ElementoBuffer *elemento
);

void extraer_buffer(
    BufferCircular *buffer,
    ElementoBuffer *elemento
);

void destruir_buffer(BufferCircular *buffer);

#endif
