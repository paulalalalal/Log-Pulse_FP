#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>
#include <sys/resource.h>

#include "memoria.h"

int memoria_residente(pid_t pid, MemoriaResidente *destino) {
    if (destino == NULL) {
        return -1;
    }
    memset(destino, 0, sizeof(*destino));

    char ruta[64];
    if (pid == 0) {
        snprintf(ruta, sizeof ruta, "/proc/self/status");
    } else {
        snprintf(ruta, sizeof ruta, "/proc/%d/status", (int)pid);
    }

    FILE *f = fopen(ruta, "r");
    if (f == NULL) {
        return -1;
    }

    char linea[256];
    long valor;
    while (fgets(linea, sizeof linea, f) != NULL) {
        if (sscanf(linea, "VmRSS: %ld", &valor) == 1) {
            destino->vmrss_kb = valor;
        } else if (sscanf(linea, "VmHWM: %ld", &valor) == 1) {
            destino->vmhwm_kb = valor;
        } else if (sscanf(linea, "RssAnon: %ld", &valor) == 1) {
            destino->anon_kb = valor;
        } else if (sscanf(linea, "RssFile: %ld", &valor) == 1) {
            destino->archivo_kb = valor;
        } else if (sscanf(linea, "RssShmem: %ld", &valor) == 1) {
            destino->compartida_kb = valor;
        }
    }

    fclose(f);
    return 0;
}

int memoria_fallos(long *menores, long *mayores) {
    struct rusage uso;
    if (getrusage(RUSAGE_SELF, &uso) != 0) {
        return -1;
    }
    if (menores != NULL) {
        *menores = uso.ru_minflt;
    }
    if (mayores != NULL) {
        *mayores = uso.ru_majflt;
    }
    return 0;
}
