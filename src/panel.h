#ifndef PANEL_H
#define PANEL_H

#include <sys/types.h>
#include "metricas.h"

/*
 * Panel de consola con ncurses. El coordinador lo usa cuando la salida es una
 * terminal; si no (tuberia, archivo), imprime texto plano.
 *
 * El modulo solo dibuja y lee teclas: no lee archivos ni bloquea. La espera
 * (pselect sobre la entrada estandar) la hace el coordinador, y las teclas se
 * leen con getch() en modo no bloqueante (nodelay).
 */

typedef enum {
    PANEL_TRAB_ACTIVO = 0,
    PANEL_TRAB_PAUSADO,
    PANEL_TRAB_FINALIZADO,
    PANEL_TRAB_ERROR,     /* termino con codigo distinto de 0 */
    PANEL_TRAB_CAIDO      /* murio por una senal (por ejemplo kill -9) */
} PanelEstadoTrabajador;

typedef struct {
    pid_t pid;
    const char *archivo;
    PanelEstadoTrabajador estado;
    int detalle;          /* codigo de salida o numero de senal */
    long registros;       /* lineas procesadas por este trabajador */
    long vmrss_kb;        /* memoria residente del trabajador (0 = sin dato) */
} PanelTrabajador;

typedef struct {
    const Metricas *metricas;          /* metricas combinadas de todos */
    double segundos;                   /* tiempo transcurrido */
    double rps_actual;                 /* peticiones/s en la ultima ventana */
    double rps_promedio;               /* peticiones/s desde el inicio */
    int modo_vivo;
    int pausado;
    int finalizado;                    /* ya no quedan trabajadores activos */
    pid_t pid_coordinador;
    long vmrss_coordinador_kb;
    const PanelTrabajador *trabajadores;
    int cantidad_trabajadores;
} DatosPanel;

typedef enum {
    PANEL_TECLA_NINGUNA = 0,
    PANEL_TECLA_SALIR,        /* q */
    PANEL_TECLA_PAUSA,        /* p */
    PANEL_TECLA_EXPORTAR,     /* e */
    PANEL_TECLA_REDIMENSION,  /* la terminal cambio de tamano */
    PANEL_TECLA_OTRA
} PanelTecla;

/* Entra en modo ncurses (cbreak, sin eco, teclado no bloqueante).
 * Devuelve 0 si pudo y -1 si no. Llamar DESPUES de instalar los manejadores
 * de senales propios, para que ncurses no los reemplace. */
int panel_iniciar(void);

/* Restaura la terminal. Se puede llamar varias veces. */
void panel_cerrar(void);

/* Lee una tecla sin bloquear. Devuelve PANEL_TECLA_NINGUNA si no hay. */
PanelTecla panel_leer_tecla(void);

/* Agrega una linea al registro de eventos que se muestra en el panel. */
void panel_evento(const char *texto);

/* Muestra un mensaje destacado durante unos segundos (ej. "CSV exportado"). */
void panel_mensaje(const char *texto);

/* Redibuja todo el panel. */
void panel_dibujar(const DatosPanel *datos);

#endif
