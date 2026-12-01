#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lector.h"

#define TAM_BLOQUE (64 * 1024)
/* En modo vivo, una "linea" sin '\n' mas larga que esto se entrega cortada
 * para que un archivo defectuoso no haga crecer la memoria sin limite. */
#define LIMITE_LINEA_VIVA (1024 * 1024)

/* Tuberia para despertar al lector desde un manejador de senales. */
static int g_despertar[2] = { -1, -1 };
static volatile int g_despertar_escritura = -1;

struct LectorArchivo {
    ModoLectura modo;
    int fd;
    size_t tamano;

    /* modo mmap */
    const char *mapa;
    size_t posicion;

    /* modo read */
    char *bufer;
    size_t capacidad;
    size_t inicio;   /* primer byte sin entregar */
    size_t fin;      /* fin de los datos validos */
    int fin_de_archivo;

    /* modo vivo */
    char *ruta;
    int fd_inotify;
    int wd_archivo;
    int wd_directorio;
    dev_t dispositivo;     /* identidad (dev, inodo) del archivo abierto */
    ino_t inodo;
    off_t leido;           /* bytes leidos del archivo actual */
    int cambio_pendiente;  /* el archivo fue rotado: vaciar el viejo y cambiar */
};

/* ------------------------------------------------------------------ */
/*                           MODO VIVO (inotify)                        */
/* ------------------------------------------------------------------ */

void lector_despertar(void) {
    int guardado = errno;
    int fd = g_despertar_escritura;

    if (fd >= 0) {
        char byte = 1;
        ssize_t r = write(fd, &byte, 1);
        (void)r; /* tuberia no bloqueante: si esta llena ya hay un aviso */
    }
    errno = guardado;
}

static void vivo_cerrar_archivo(LectorArchivo *l) {
    if (l->wd_archivo >= 0) {
        (void)inotify_rm_watch(l->fd_inotify, l->wd_archivo);
        l->wd_archivo = -1;
    }
    if (l->fd >= 0) {
        close(l->fd);
        l->fd = -1;
    }
}

/* Abre el archivo de la ruta. desde_final = 1: solo se procesara lo nuevo
 * (lseek al final); 0: se lee desde el principio (archivo recien creado). */
static int vivo_abrir_archivo(LectorArchivo *l, int desde_final) {
    int fd = open(l->ruta, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }

    struct stat st;
    if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        errno = EINVAL;
        return -1;
    }

    off_t pos = 0;
    if (desde_final) {
        pos = lseek(fd, 0, SEEK_END);
        if (pos < 0) {
            int e = errno;
            close(fd);
            errno = e;
            return -1;
        }
    }

    l->fd = fd;
    l->dispositivo = st.st_dev;
    l->inodo = st.st_ino;
    l->leido = pos;
    l->inicio = 0;
    l->fin = 0;

    /* Si el watch falla, el del directorio igual despierta al lector. */
    l->wd_archivo = inotify_add_watch(
        l->fd_inotify, l->ruta,
        IN_MODIFY | IN_ATTRIB | IN_MOVE_SELF | IN_DELETE_SELF);

    return 0;
}

/* Descarta los avisos pendientes; solo sirven para despertar, el estado real
 * se comprueba despues con stat()/fstat(). */
static void vivo_vaciar_eventos(LectorArchivo *l) {
    char evento[4096]
        __attribute__((aligned(__alignof__(struct inotify_event))));

    while (read(l->fd_inotify, evento, sizeof evento) > 0) {
        /* nada: solo se consume */
    }
}

/*
 * Se llama al llegar al final del contenido actual. Revisa:
 *   - el archivo aun no existia y ya aparecio  -> abrirlo desde el inicio
 *   - el inodo de la ruta cambio (rotacion)    -> marcar cambio pendiente
 *   - el tamano es menor que lo leido (truncado) -> volver al inicio
 * Devuelve 1 si algo cambio (hay que reintentar), 0 si no, -1 si error.
 */
static int vivo_revisar(LectorArchivo *l) {
    struct stat de_ruta;

    if (stat(l->ruta, &de_ruta) != 0) {
        return 0; /* no existe (todavia o ya no): esperar el aviso */
    }

    if (l->fd < 0) {
        return vivo_abrir_archivo(l, 0) == 0 ? 1 : 0;
    }

    if (de_ruta.st_ino != l->inodo || de_ruta.st_dev != l->dispositivo) {
        l->cambio_pendiente = 1;
        return 1;
    }

    struct stat abierto;
    if (fstat(l->fd, &abierto) == 0 && abierto.st_size < l->leido) {
        if (lseek(l->fd, 0, SEEK_SET) < 0) {
            return -1;
        }
        l->leido = 0;
        l->inicio = 0;
        l->fin = 0;
        return 1;
    }

    return 0;
}

static int siguiente_vivo(LectorArchivo *l, const char **linea, size_t *longitud) {
    for (;;) {
        /* 1. Hay una linea completa en el bufer? */
        char *p = memchr(l->bufer + l->inicio, '\n', l->fin - l->inicio);
        if (p != NULL) {
            size_t n = (size_t)(p - (l->bufer + l->inicio)) + 1;
            *linea = l->bufer + l->inicio;
            *longitud = n;
            l->inicio += n;
            return 1;
        }

        if (l->fd >= 0) {
            /* 2. Leer lo que haya disponible. */
            if (l->inicio > 0) {
                memmove(l->bufer, l->bufer + l->inicio, l->fin - l->inicio);
                l->fin -= l->inicio;
                l->inicio = 0;
            }

            if (l->fin == l->capacidad) {
                if (l->capacidad >= LIMITE_LINEA_VIVA) {
                    *linea = l->bufer;
                    *longitud = l->fin;
                    l->inicio = l->fin;
                    return 1;
                }
                char *nb = realloc(l->bufer, l->capacidad * 2);
                if (nb == NULL) {
                    errno = ENOMEM;
                    return -1;
                }
                l->bufer = nb;
                l->capacidad *= 2;
            }

            ssize_t n = read(l->fd, l->bufer + l->fin, l->capacidad - l->fin);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return -1;
            }
            if (n > 0) {
                l->fin += (size_t)n;
                l->leido += n;
                continue;
            }

            /* n == 0: se llego al final del contenido actual. Si el archivo
             * fue rotado, lo que queda sin '\n' ya no se completara: se
             * entrega como linea y despues se cambia al archivo nuevo. */
            if (l->cambio_pendiente) {
                if (l->inicio < l->fin) {
                    *linea = l->bufer + l->inicio;
                    *longitud = l->fin - l->inicio;
                    l->inicio = l->fin;
                    return 1;
                }
                vivo_cerrar_archivo(l);
                l->cambio_pendiente = 0;
                (void)vivo_abrir_archivo(l, 0); /* si falla, se espera */
                continue;
            }
        }

        /* 3. Rotacion, truncado o aparicion del archivo? */
        int cambio = vivo_revisar(l);
        if (cambio < 0) {
            return -1;
        }
        if (cambio == 1) {
            continue;
        }

        /* 4. Nada que hacer: dormir hasta un aviso de inotify o de parada.
         * Los watches existen desde antes de leer, asi que una escritura
         * posterior a la lectura anterior siempre deja un aviso pendiente. */
        struct pollfd esperas[2] = {
            { .fd = l->fd_inotify,  .events = POLLIN },
            { .fd = g_despertar[0], .events = POLLIN }
        };

        if (poll(esperas, 2, -1) < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }

        if (esperas[1].revents & POLLIN) {
            return 0; /* parada solicitada */
        }
        if (esperas[0].revents & POLLIN) {
            vivo_vaciar_eventos(l);
        }
    }
}

static LectorArchivo *abrir_vivo(const char *ruta) {
    LectorArchivo *l = calloc(1, sizeof(*l));
    if (l == NULL) {
        errno = ENOMEM;
        return NULL;
    }

    l->modo = LECTOR_VIVO;
    l->fd = -1;
    l->fd_inotify = -1;
    l->wd_archivo = -1;
    l->wd_directorio = -1;
    l->ruta = strdup(ruta);
    l->capacidad = TAM_BLOQUE;
    l->bufer = malloc(l->capacidad);

    char *directorio = strdup(ruta);

    if (l->ruta == NULL || l->bufer == NULL || directorio == NULL) {
        errno = ENOMEM;
        goto fallo;
    }

    /* Directorio que contiene el archivo (para ver su creacion/rotacion). */
    char *barra = strrchr(directorio, '/');
    if (barra == NULL) {
        strcpy(directorio, ".");
    } else if (barra == directorio) {
        directorio[1] = '\0';
    } else {
        *barra = '\0';
    }

    if (g_despertar[0] < 0 &&
        pipe2(g_despertar, O_NONBLOCK | O_CLOEXEC) != 0) {
        goto fallo;
    }
    g_despertar_escritura = g_despertar[1];

    l->fd_inotify = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (l->fd_inotify < 0) {
        goto fallo;
    }

    l->wd_directorio = inotify_add_watch(
        l->fd_inotify, directorio,
        IN_CREATE | IN_MOVED_TO | IN_DELETE | IN_MOVED_FROM);
    if (l->wd_directorio < 0) {
        goto fallo;
    }

    /* Si el archivo ya existe se sigue desde el final (solo lo nuevo).
     * Si no existe, se espera a que aparezca. */
    (void)vivo_abrir_archivo(l, 1);

    free(directorio);
    return l;

fallo: {
        int e = errno;
        free(directorio);
        lector_cerrar(l);
        errno = e;
        return NULL;
    }
}

LectorArchivo *lector_abrir(const char *ruta, ModoLectura modo) {
    if (modo == LECTOR_VIVO) {
        return abrir_vivo(ruta);
    }

    int fd = open(ruta, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return NULL;
    }

    struct stat st;
    if (fstat(fd, &st) < 0) {
        int e = errno;
        close(fd);
        errno = e;
        return NULL;
    }

    if (S_ISDIR(st.st_mode)) {
        close(fd);
        errno = EISDIR;
        return NULL;
    }

    LectorArchivo *l = calloc(1, sizeof(*l));
    if (l == NULL) {
        close(fd);
        errno = ENOMEM;
        return NULL;
    }

    l->fd = fd;
    l->tamano = S_ISREG(st.st_mode) ? (size_t)st.st_size : 0;
    l->modo = modo;

    /* Un archivo no regular no se puede mapear: se usa read(). */
    if (!S_ISREG(st.st_mode) && modo != LECTOR_READ) {
        l->modo = LECTOR_READ;
    }

    if (l->modo == LECTOR_READ) {
        l->capacidad = TAM_BLOQUE;
        l->bufer = malloc(l->capacidad);
        if (l->bufer == NULL) {
            close(fd);
            free(l);
            errno = ENOMEM;
            return NULL;
        }
        return l;
    }

    /* mmap: un archivo vacio no se puede mapear (longitud 0 da EINVAL);
     * se trata como un archivo sin lineas. */
    if (l->tamano > 0) {
        void *m = mmap(NULL, l->tamano, PROT_READ, MAP_PRIVATE, fd, 0);
        if (m == MAP_FAILED) {
            int e = errno;
            close(fd);
            free(l);
            errno = e;
            return NULL;
        }
        l->mapa = m;

        if (l->modo == LECTOR_MMAP) {
            /* Es solo una sugerencia: si falla, se sigue sin ella. */
            (void)madvise(m, l->tamano, MADV_SEQUENTIAL);
        }
    }

    return l;
}

static int siguiente_mmap(LectorArchivo *l, const char **linea, size_t *longitud) {
    if (l->mapa == NULL || l->posicion >= l->tamano) {
        return 0;
    }

    const char *p = l->mapa + l->posicion;
    size_t restante = l->tamano - l->posicion;
    const char *salto = memchr(p, '\n', restante);

    size_t n = salto != NULL ? (size_t)(salto - p) + 1 : restante;

    *linea = p;
    *longitud = n;
    l->posicion += n;
    return 1;
}

static int siguiente_read(LectorArchivo *l, const char **linea, size_t *longitud) {
    for (;;) {
        char *p = memchr(l->bufer + l->inicio, '\n', l->fin - l->inicio);

        if (p != NULL) {
            size_t n = (size_t)(p - (l->bufer + l->inicio)) + 1;
            *linea = l->bufer + l->inicio;
            *longitud = n;
            l->inicio += n;
            return 1;
        }

        if (l->fin_de_archivo) {
            if (l->inicio < l->fin) { /* ultima linea sin '\n' */
                *linea = l->bufer + l->inicio;
                *longitud = l->fin - l->inicio;
                l->inicio = l->fin;
                return 1;
            }
            return 0;
        }

        /* Hace falta leer mas: se compacta lo pendiente al inicio del bufer. */
        if (l->inicio > 0) {
            memmove(l->bufer, l->bufer + l->inicio, l->fin - l->inicio);
            l->fin -= l->inicio;
            l->inicio = 0;
        }

        /* Linea mas larga que el bufer: se duplica la capacidad. */
        if (l->fin == l->capacidad) {
            size_t nueva = l->capacidad * 2;
            char *nb = realloc(l->bufer, nueva);
            if (nb == NULL) {
                errno = ENOMEM;
                return -1;
            }
            l->bufer = nb;
            l->capacidad = nueva;
        }

        ssize_t n = read(l->fd, l->bufer + l->fin, l->capacidad - l->fin);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            l->fin_de_archivo = 1;
        } else {
            l->fin += (size_t)n;
        }
    }
}

int lector_siguiente(LectorArchivo *l, const char **linea, size_t *longitud) {
    if (l == NULL || linea == NULL || longitud == NULL) {
        errno = EINVAL;
        return -1;
    }
    switch (l->modo) {
    case LECTOR_VIVO:
        return siguiente_vivo(l, linea, longitud);
    case LECTOR_READ:
        return siguiente_read(l, linea, longitud);
    default:
        return siguiente_mmap(l, linea, longitud);
    }
}

size_t lector_tamano(const LectorArchivo *l) {
    return l != NULL ? l->tamano : 0;
}

ModoLectura lector_modo(const LectorArchivo *l) {
    return l != NULL ? l->modo : LECTOR_READ;
}

void lector_descartar_cache(LectorArchivo *l) {
    if (l != NULL) {
        (void)posix_fadvise(l->fd, 0, 0, POSIX_FADV_DONTNEED);
    }
}

void lector_cerrar(LectorArchivo *l) {
    if (l == NULL) {
        return;
    }
    if (l->mapa != NULL) {
        munmap((void *)l->mapa, l->tamano);
    }
    if (l->modo == LECTOR_VIVO) {
        vivo_cerrar_archivo(l);
        if (l->fd_inotify >= 0) {
            close(l->fd_inotify); /* cierra tambien sus watches */
        }
        free(l->ruta);

        g_despertar_escritura = -1; /* antes de cerrar, por el manejador */
        if (g_despertar[0] >= 0) {
            close(g_despertar[0]);
            close(g_despertar[1]);
            g_despertar[0] = g_despertar[1] = -1;
        }
    } else {
        close(l->fd);
    }
    free(l->bufer);
    free(l);
}

int lector_modo_desde_texto(const char *texto, ModoLectura *modo) {
    if (texto == NULL || modo == NULL) {
        return -1;
    }
    if (strcmp(texto, "mmap") == 0) {
        *modo = LECTOR_MMAP;
    } else if (strcmp(texto, "mmap-sin-madvise") == 0) {
        *modo = LECTOR_MMAP_SIN_MADVISE;
    } else if (strcmp(texto, "read") == 0) {
        *modo = LECTOR_READ;
    } else if (strcmp(texto, "vivo") == 0) {
        *modo = LECTOR_VIVO;
    } else {
        return -1;
    }
    return 0;
}
