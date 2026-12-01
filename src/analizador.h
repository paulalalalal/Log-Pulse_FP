#ifndef ANALIZADOR_H
#define ANALIZADOR_H

#include "ipc.h"

int ejecutar_trabajador(
    const char *nombre_archivo,
    int numero_hilos,
    MemoriaTrabajador *memoria,
    int modo_vivo
);

void mostrar_resultados(const Metricas *resumen);

#endif