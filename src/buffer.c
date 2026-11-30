
#include "buffer.h"

void inicializar_buffer(BufferCircular *buffer) {
    buffer->inicio = 0;
    buffer->fin = 0;
    buffer->cantidad = 0;

    pthread_mutex_init(&buffer->mutex, NULL);

    pthread_cond_init(&buffer->no_vacio, NULL);
    pthread_cond_init(&buffer->no_lleno, NULL);
}

void insertar_buffer(
    BufferCircular *buffer,
    const ElementoBuffer *elemento
) {
    pthread_mutex_lock(&buffer->mutex);

    while (buffer->cantidad == CAPACIDAD_BUFFER) {
        pthread_cond_wait(
            &buffer->no_lleno,
            &buffer->mutex
        );
    }

    buffer->elementos[buffer->fin] = *elemento;

    buffer->fin =
        (buffer->fin + 1) % CAPACIDAD_BUFFER;

    buffer->cantidad++;

    pthread_cond_signal(&buffer->no_vacio);

    pthread_mutex_unlock(&buffer->mutex);
}

void extraer_buffer(
    BufferCircular *buffer,
    ElementoBuffer *elemento
) {
    pthread_mutex_lock(&buffer->mutex);

    while (buffer->cantidad == 0) {
        pthread_cond_wait(
            &buffer->no_vacio,
            &buffer->mutex
        );
    }

    *elemento = buffer->elementos[buffer->inicio];

    buffer->inicio =
        (buffer->inicio + 1) % CAPACIDAD_BUFFER;

    buffer->cantidad--;

    pthread_cond_signal(&buffer->no_lleno);

    pthread_mutex_unlock(&buffer->mutex);
}

void destruir_buffer(BufferCircular *buffer) {
    pthread_mutex_destroy(&buffer->mutex);

    pthread_cond_destroy(&buffer->no_vacio);
    pthread_cond_destroy(&buffer->no_lleno);
}
