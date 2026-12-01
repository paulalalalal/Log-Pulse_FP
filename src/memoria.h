#ifndef MEMORIA_H
#define MEMORIA_H

#include <sys/types.h>

/* Memoria residente de un proceso, en KiB, leida de /proc/<pid>/status. */
typedef struct {
    long vmrss_kb;    /* total residente (anonima + archivos + compartida) */
    long vmhwm_kb;    /* maximo residente alcanzado ("high water mark")   */
    long anon_kb;     /* RssAnon:  heap, pila (memoria propia)            */
    long archivo_kb;  /* RssFile:  paginas de archivos mapeados (mmap)    */
    long compartida_kb; /* RssShmem: segmento compartido (/dev/shm)       */
} MemoriaResidente;

/* pid = 0 significa el proceso actual. Devuelve 0 si pudo leer, -1 si no
 * (por ejemplo, el proceso ya termino). Los campos que el kernel no entregue
 * quedan en 0. */
int memoria_residente(pid_t pid, MemoriaResidente *destino);

/* Fallos de pagina acumulados del proceso actual (getrusage). */
int memoria_fallos(long *menores, long *mayores);

#endif
