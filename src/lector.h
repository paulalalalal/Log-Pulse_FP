#ifndef LECTOR_H
#define LECTOR_H

#include <stddef.h>

/*
 * Lector de lineas con dos estrategias intercambiables, para poder comparar
 * experimentalmente mmap() contra read():
 *
 *   LECTOR_MMAP              mapea el archivo completo (PROT_READ, MAP_PRIVATE)
 *                            y avisa con madvise(MADV_SEQUENTIAL).
 *   LECTOR_MMAP_SIN_MADVISE  igual, pero sin el aviso (solo para la medicion).
 *   LECTOR_READ              read() sobre un bufer propio de 64 KiB.
 *   LECTOR_VIVO              sigue el archivo mientras otro proceso lo escribe
 *                            (como tail -f): procesa solo lo NUEVO, espera con
 *                            inotify + poll (sin espera activa) y detecta la
 *                            rotacion del log por cambio de inodo (stat/fstat)
 *                            y el truncado (tamano menor al offset leido).
 *                            Si el archivo no existe todavia, espera a que
 *                            aparezca y lo lee desde el principio.
 *
 * Si el archivo no es regular (tuberia, dispositivo) no se puede mapear y se
 * usa read() automaticamente.
 */
typedef enum {
    LECTOR_MMAP = 0,
    LECTOR_MMAP_SIN_MADVISE,
    LECTOR_READ,
    LECTOR_VIVO
} ModoLectura;

typedef struct LectorArchivo LectorArchivo;

/* Abre el archivo. Devuelve NULL si falla (errno queda establecido).
 * En modo vivo el directorio debe existir; el archivo, no. */
LectorArchivo *lector_abrir(const char *ruta, ModoLectura modo);

/*
 * Entrega la siguiente linea INCLUYENDO el '\n' final si existe (igual que
 * getline). La linea NO termina en '\0'; hay que usar *longitud. El puntero es
 * valido solo hasta la siguiente llamada.
 *
 * Devuelve 1 si hay linea, 0 si se llego al final y -1 si hubo error.
 * En modo vivo BLOQUEA hasta que haya una linea completa y solo devuelve 0
 * cuando alguien llama a lector_despertar().
 */
int lector_siguiente(LectorArchivo *lector, const char **linea, size_t *longitud);

/*
 * Pide que un lector en modo vivo deje de esperar y devuelva 0.
 * Es async-signal-safe: se llama desde el manejador de SIGINT/SIGTERM (una
 * senal puede llegar a otro hilo y no interrumpiria el poll del lector).
 */
void lector_despertar(void);

/* Tamano del archivo en bytes (0 si no es regular). */
size_t lector_tamano(const LectorArchivo *lector);

/* Modo realmente usado (puede diferir del pedido si el archivo no es regular). */
ModoLectura lector_modo(const LectorArchivo *lector);

/*
 * Pide al kernel que descarte del cache de paginas el contenido del archivo,
 * para medir lecturas "en frio" (genera fallos mayores). Es solo una sugerencia.
 */
void lector_descartar_cache(LectorArchivo *lector);

/* Libera todo: munmap, close y memoria dinamica. Acepta NULL. */
void lector_cerrar(LectorArchivo *lector);

/* Convierte un texto ("mmap", "read", "mmap-sin-madvise", "vivo") a ModoLectura.
 * Devuelve 0 si lo reconoce y -1 si no. */
int lector_modo_desde_texto(const char *texto, ModoLectura *modo);

#endif
