#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/mman.h>
#include <sys/stat.h>

#include "ipc.h"

MemoriaCompartida *crear_memoria(
    const char *nombre,
    int cantidad
) {
    if (cantidad < 1 || cantidad > MAX_TRABAJADORES) {
        errno = EINVAL;
        return NULL;
    }

    int fd = shm_open(
        nombre,
        O_CREAT | O_EXCL | O_RDWR,
        0600
    );

    if (fd == -1) {
        perror("Error en shm_open");
        return NULL;
    }

    if (ftruncate(fd, sizeof(MemoriaCompartida)) == -1) {
        perror("Error en ftruncate");
        close(fd);
        shm_unlink(nombre);
        return NULL;
    }

    MemoriaCompartida *memoria = mmap(
        NULL,
        sizeof(MemoriaCompartida),
        PROT_READ | PROT_WRITE,
        MAP_SHARED,
        fd,
        0
    );

    close(fd);

    if (memoria == MAP_FAILED) {
        perror("Error en mmap");
        shm_unlink(nombre);
        return NULL;
    }

    for (int i = 0; i < cantidad; i++) {

        if (sem_init(
            &memoria->trabajadores[i].semaforo,
            1,
            1
        ) == -1) {

            perror("Error creando semaforo");

            for (int j = 0; j < i; j++) {
                sem_destroy(
                    &memoria->trabajadores[j].semaforo
                );
            }

            munmap(memoria, sizeof(MemoriaCompartida));
            shm_unlink(nombre);
            return NULL;
        }

        inicializar_metricas(
            &memoria->trabajadores[i].metricas
        );

        memoria->trabajadores[i].segundos = 0;
        memoria->trabajadores[i].finalizado = 0;
    }

    return memoria;
}

void liberar_memoria(
    MemoriaCompartida *memoria,
    const char *nombre,
    int cantidad
) {
    if (memoria == NULL) {
        return;
    }

    for (int i = 0; i < cantidad; i++) {
        sem_destroy(
            &memoria->trabajadores[i].semaforo
        );
    }

    munmap(memoria, sizeof(MemoriaCompartida));
    shm_unlink(nombre);
}

int publicar_metricas(
    MemoriaTrabajador *trabajador,
    const Metricas *metricas,
    double segundos,
    int finalizado
) {
    while (sem_wait(&trabajador->semaforo) == -1) {
        if (errno != EINTR) {
            return -1;
        }
    }

    trabajador->metricas = *metricas;
    trabajador->segundos = segundos;
    trabajador->finalizado = finalizado;

    return sem_post(&trabajador->semaforo);
}

int enviar_estado(
    int descriptor,
    int trabajador,
    int estado
) {
    MensajeEstado mensaje = {
        .pid = getpid(),
        .trabajador = trabajador,
        .estado = estado
    };

    ssize_t escritos;

    do {
        escritos = write(
            descriptor,
            &mensaje,
            sizeof(mensaje)
        );
    } while (escritos == -1 && errno == EINTR);

    return escritos == sizeof(mensaje) ? 0 : -1;
}