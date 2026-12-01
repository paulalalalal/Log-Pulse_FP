#define _POSIX_C_SOURCE 200809L

#include <ncurses.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "panel.h"

#define TOP 10
#define MAX_EVENTOS 3
#define LARGO_EVENTO 120
#define SEGUNDOS_MENSAJE 6

/* Solo ASCII: ncurses sin soporte ancho cuenta cada byte como una columna. */

#define PAR_OK 1
#define PAR_ERROR 2
#define PAR_AVISO 3
#define PAR_TITULO 4

static int activo = 0;
static SCREEN *pantalla = NULL;

static char eventos[MAX_EVENTOS][LARGO_EVENTO];
static int cantidad_eventos = 0;

static char mensaje[LARGO_EVENTO];
static time_t mensaje_desde = 0;

/* ------------------------------------------------------------------ */
/*                         Utilidades de formato                        */
/* ------------------------------------------------------------------ */

/* 1234567 -> "1 234 567" (como en el enunciado). */
static void miles(long valor, char *destino, size_t capacidad) {
    char crudo[32];
    int n = snprintf(crudo, sizeof crudo, "%ld", valor < 0 ? -valor : valor);
    size_t pos = 0;

    if (valor < 0 && pos + 1 < capacidad) {
        destino[pos++] = '-';
    }
    for (int i = 0; i < n && pos + 2 < capacidad; i++) {
        if (i > 0 && (n - i) % 3 == 0) {
            destino[pos++] = ' ';
        }
        destino[pos++] = crudo[i];
    }
    destino[pos] = '\0';
}

static void tamano_humano(double bytes, char *destino, size_t capacidad) {
    static const char *unidades[] = { "B", "KB", "MB", "GB", "TB" };
    int u = 0;

    while (bytes >= 1024.0 && u < 4) {
        bytes /= 1024.0;
        u++;
    }
    if (u == 0) {
        snprintf(destino, capacidad, "%.0f %s", bytes, unidades[u]);
    } else {
        snprintf(destino, capacidad, "%.1f %s", bytes, unidades[u]);
    }
}

static void kb_humano(long kb, char *destino, size_t capacidad) {
    if (kb <= 0) {
        snprintf(destino, capacidad, "-");
    } else {
        tamano_humano((double)kb * 1024.0, destino, capacidad);
    }
}

static void hora_hms(double segundos, char *destino, size_t capacidad) {
    long s = (long)segundos;
    if (s < 0) {
        s = 0;
    }
    if (s > 359999) { /* 99:59:59 */
        s = 359999;
    }
    snprintf(destino, capacidad, "%02ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60);
}

/* Escribe texto formateado recortado a 'ancho' columnas. */
static void escribir(int y, int x, int ancho, const char *formato, ...) {
    if (ancho <= 0) {
        return;
    }
    char tmp[512];
    va_list args;
    va_start(args, formato);
    vsnprintf(tmp, sizeof tmp, formato, args);
    va_end(args);
    mvaddnstr(y, x, tmp, ancho);
}

/* Copia 'texto' en 'ancho' caracteres; si no cabe, conserva el principio y
 * termina en "~". */
static void recortar(char *destino, size_t ancho, const char *texto) {
    size_t n = strlen(texto);
    if (ancho == 0) {
        return;
    }
    if (n < ancho) {
        memcpy(destino, texto, n + 1);
    } else if (ancho == 1) {
        destino[0] = '\0';
    } else {
        memcpy(destino, texto, ancho - 2);
        destino[ancho - 2] = '~';
        destino[ancho - 1] = '\0';
    }
}

/* Igual, pero conserva el final (para rutas de archivo). */
static void recortar_inicio(char *destino, size_t ancho, const char *texto) {
    size_t n = strlen(texto);
    if (ancho == 0) {
        return;
    }
    if (n < ancho) {
        memcpy(destino, texto, n + 1);
    } else if (ancho == 1) {
        destino[0] = '\0';
    } else {
        destino[0] = '~';
        memcpy(destino + 1, texto + n - (ancho - 2), ancho - 1);
    }
}

static attr_t estilo(short par, attr_t alternativo) {
    return has_colors() ? (attr_t)COLOR_PAIR(par) | A_BOLD : alternativo;
}

/* ------------------------------------------------------------------ */
/*                    Seleccion de los 10 mejores (top N)                */
/* ------------------------------------------------------------------ */

/* Mismo orden que el CSV: mayor cantidad primero, desempate por texto. */
static int mejor_ip(const MetricaIP *a, const MetricaIP *b) {
    return a->cantidad != b->cantidad ? a->cantidad > b->cantidad
                                      : strcmp(a->valor, b->valor) < 0;
}

static int mejor_url(const MetricaURL *a, const MetricaURL *b) {
    return a->cantidad != b->cantidad ? a->cantidad > b->cantidad
                                      : strcmp(a->valor, b->valor) < 0;
}

static double promedio_url(const MetricaURL *u) {
    return u->registros_con_tiempo > 0
               ? u->tiempo_total / (double)u->registros_con_tiempo : 0.0;
}

static int mas_lenta(const MetricaURL *a, const MetricaURL *b) {
    double x = promedio_url(a), y = promedio_url(b);
    return x != y ? x > y : strcmp(a->valor, b->valor) < 0;
}

/* Insercion en un arreglo ordenado de tamano TOP: O(n*TOP), sin reservar
 * memoria ni ordenar toda la tabla en cada refresco. */
#define SELECCIONAR_TOP(salida, total, lista, tipo, mejor, filtro)          \
    do {                                                                    \
        int n_ = 0;                                                         \
        for (int i_ = 0; i_ < (total); i_++) {                              \
            const tipo *c_ = &(lista)[i_];                                  \
            if (!(filtro)) {                                                \
                continue;                                                   \
            }                                                               \
            int pos_ = n_;                                                  \
            while (pos_ > 0 && mejor(c_, (salida)[pos_ - 1])) {             \
                pos_--;                                                     \
            }                                                               \
            if (pos_ >= TOP) {                                              \
                continue;                                                   \
            }                                                               \
            if (n_ < TOP) {                                                 \
                n_++;                                                       \
            }                                                               \
            memmove(&(salida)[pos_ + 1], &(salida)[pos_],                   \
                    (size_t)(n_ - 1 - pos_) * sizeof((salida)[0]));         \
            (salida)[pos_] = c_;                                            \
        }                                                                   \
        cantidad_ = n_;                                                     \
    } while (0)

/* ------------------------------------------------------------------ */
/*                              Ciclo de vida                           */
/* ------------------------------------------------------------------ */

int panel_iniciar(void) {
    if (activo) {
        return 0;
    }
    /* newterm (en vez de initscr) permite liberar todo con delscreen() al
     * cerrar, para que valgrind no vea memoria interna de ncurses. */
    pantalla = newterm(NULL, stdout, stdin);
    if (pantalla == NULL) {
        return -1;
    }
    set_term(pantalla);

    cbreak();               /* teclas sin Enter; Ctrl+C sigue generando SIGINT */
    noecho();
    keypad(stdscr, TRUE);   /* KEY_RESIZE y teclas especiales */
    nodelay(stdscr, TRUE);  /* getch() nunca bloquea */
    curs_set(0);

    if (has_colors()) {
        start_color();
        use_default_colors();
        init_pair(PAR_OK, COLOR_GREEN, -1);
        init_pair(PAR_ERROR, COLOR_RED, -1);
        init_pair(PAR_AVISO, COLOR_YELLOW, -1);
        init_pair(PAR_TITULO, COLOR_CYAN, -1);
    }

    activo = 1;
    return 0;
}

void panel_cerrar(void) {
    if (!activo) {
        return;
    }
    endwin();
    delscreen(pantalla);
    pantalla = NULL;
    activo = 0;
}

PanelTecla panel_leer_tecla(void) {
    if (!activo) {
        return PANEL_TECLA_NINGUNA;
    }

    int c = getch();

    switch (c) {
    case ERR:
        return PANEL_TECLA_NINGUNA;
    case 'q':
    case 'Q':
        return PANEL_TECLA_SALIR;
    case 'p':
    case 'P':
        return PANEL_TECLA_PAUSA;
    case 'e':
    case 'E':
        return PANEL_TECLA_EXPORTAR;
    case KEY_RESIZE:
        return PANEL_TECLA_REDIMENSION;
    default:
        return PANEL_TECLA_OTRA;
    }
}

void panel_evento(const char *texto) {
    while (*texto == '\n') {
        texto++;
    }

    char limpio[LARGO_EVENTO - 12];
    snprintf(limpio, sizeof limpio, "%s", texto);
    size_t n = strlen(limpio);
    while (n > 0 && (limpio[n - 1] == '\n' || limpio[n - 1] == '\r')) {
        limpio[--n] = '\0';
    }

    if (cantidad_eventos == MAX_EVENTOS) {
        memmove(eventos[0], eventos[1], (MAX_EVENTOS - 1) * LARGO_EVENTO);
        cantidad_eventos--;
    }

    time_t t = time(NULL);
    struct tm fecha;
    localtime_r(&t, &fecha);
    snprintf(eventos[cantidad_eventos++], LARGO_EVENTO, "%02d:%02d:%02d %s",
             fecha.tm_hour, fecha.tm_min, fecha.tm_sec, limpio);
}

void panel_mensaje(const char *texto) {
    snprintf(mensaje, sizeof mensaje, "%s", texto);
    mensaje_desde = time(NULL);
}

/* ------------------------------------------------------------------ */
/*                                 Dibujo                               */
/* ------------------------------------------------------------------ */

static void barra_completa(int y, attr_t atributo, int columnas) {
    attron(atributo);
    mvhline(y, 0, ' ', columnas);
}

static void dibujar_titulo(const DatosPanel *d, int columnas) {
    char tiempo[32], rss[24];
    hora_hms(d->segundos, tiempo, sizeof tiempo);
    kb_humano(d->vmrss_coordinador_kb, rss, sizeof rss);

    barra_completa(0, A_REVERSE, columnas);
    escribir(0, 1, columnas - 2, "LogPulse | %s | %s | PID %d | RSS %s",
             d->modo_vivo ? "VIVO" : "LOTE", tiempo, (int)d->pid_coordinador, rss);

    const char *estado = d->pausado ? "[PAUSADO]"
                         : d->finalizado ? "[FINALIZADO]" : "[EN EJECUCION]";
    int x = columnas - (int)strlen(estado) - 1;
    if (x > 0) {
        escribir(0, x, columnas - x, "%s", estado);
    }
    attroff(A_REVERSE);
}

static void dibujar_resumen(const DatosPanel *d, int y, int x, int ancho) {
    const Metricas *m = d->metricas;
    char a[32], b[32], c[32], e[32];

    attron(estilo(PAR_TITULO, A_BOLD));
    escribir(y, x, ancho, "RESUMEN");
    attroff(estilo(PAR_TITULO, A_BOLD));

    miles(m->total_registros, a, sizeof a);
    escribir(y + 1, x, ancho, "Total peticiones : %s", a);

    miles((long)(d->rps_actual + 0.5), b, sizeof b);
    miles((long)(d->rps_promedio + 0.5), c, sizeof c);
    escribir(y + 2, x, ancho, "Peticiones/s     : %s (prom. %s)", b, c);

    tamano_humano((double)m->bytes_totales, e, sizeof e);
    escribir(y + 3, x, ancho, "Bytes transferidos: %s", e);

    miles(m->registros_invalidos, a, sizeof a);
    escribir(y + 4, x, ancho, "Mal formadas      : %s", a);

    if (m->registros_con_tiempo > 0) {
        escribir(y + 5, x, ancho, "T. resp. promedio : %.3f s",
                 m->tiempo_total / (double)m->registros_con_tiempo);
    } else {
        escribir(y + 5, x, ancho, "T. resp. promedio : -");
    }
}

static void dibujar_codigos(const DatosPanel *d, int y, int x, int ancho) {
    const Metricas *m = d->metricas;
    const long valores[4] = { m->codigo_2xx, m->codigo_3xx, m->codigo_4xx, m->codigo_5xx };
    const char *nombres[4] = { "2xx", "3xx", "4xx", "5xx" };
    const short pares[4] = { PAR_OK, PAR_TITULO, PAR_AVISO, PAR_ERROR };
    long total = valores[0] + valores[1] + valores[2] + valores[3];

    attron(estilo(PAR_TITULO, A_BOLD));
    escribir(y, x, ancho, "CODIGOS HTTP");
    attroff(estilo(PAR_TITULO, A_BOLD));

    int barra = ancho - 30;
    if (barra > 24) {
        barra = 24;
    }

    for (int i = 0; i < 4; i++) {
        double pct = total > 0 ? 100.0 * (double)valores[i] / (double)total : 0.0;
        char cantidad[32];
        miles(valores[i], cantidad, sizeof cantidad);

        escribir(y + 1 + i, x, ancho, "%s %5.1f%%", nombres[i], pct);

        int llenas = barra > 0 ? (int)(pct / 100.0 * barra + 0.5) : 0;
        if (barra > 0) {
            attron(estilo(pares[i], A_BOLD));
            for (int k = 0; k < barra; k++) {
                mvaddch(y + 1 + i, x + 11 + k, k < llenas ? '#' : '.');
            }
            attroff(estilo(pares[i], A_BOLD));
        }
        escribir(y + 1 + i, x + 12 + (barra > 0 ? barra : 0), ancho - 12 - barra,
                 "%s", cantidad);
    }
}

static void texto_estado(const PanelTrabajador *t, char *destino, size_t n,
                         attr_t *atributo) {
    switch (t->estado) {
    case PANEL_TRAB_ACTIVO:
        snprintf(destino, n, "ACTIVO");
        *atributo = estilo(PAR_OK, A_BOLD);
        break;
    case PANEL_TRAB_PAUSADO:
        snprintf(destino, n, "PAUSADO");
        *atributo = estilo(PAR_AVISO, A_BOLD);
        break;
    case PANEL_TRAB_FINALIZADO:
        snprintf(destino, n, "FINALIZADO");
        *atributo = A_NORMAL;
        break;
    case PANEL_TRAB_ERROR:
        snprintf(destino, n, "ERROR (codigo %d)", t->detalle);
        *atributo = estilo(PAR_ERROR, A_BOLD);
        break;
    default:
        snprintf(destino, n, "CAIDO (senal %d)", t->detalle);
        *atributo = estilo(PAR_ERROR, A_BOLD | A_REVERSE);
        break;
    }
}

static void dibujar_trabajadores(const DatosPanel *d, int y, int columnas, int filas_max) {
    attron(estilo(PAR_TITULO, A_BOLD));
    escribir(y, 1, columnas - 2, "TRABAJADORES (%d)", d->cantidad_trabajadores);
    attroff(estilo(PAR_TITULO, A_BOLD));

    int ancho_archivo = columnas - 1 - 4 - 8 - 20 - 13 - 10 - 6;
    if (ancho_archivo < 10) {
        ancho_archivo = 10;
    }

    attron(A_UNDERLINE);
    escribir(y + 1, 1, columnas - 2, "%-3s %-7s %-*s %-19s %12s %9s",
             "#", "PID", ancho_archivo, "ARCHIVO", "ESTADO", "REGISTROS", "RSS");
    attroff(A_UNDERLINE);

    int mostrar = d->cantidad_trabajadores < filas_max ? d->cantidad_trabajadores : filas_max;

    for (int i = 0; i < mostrar; i++) {
        const PanelTrabajador *t = &d->trabajadores[i];
        char archivo[256], estado[40], registros[32], rss[24];
        attr_t atributo;

        recortar_inicio(archivo, (size_t)ancho_archivo + 1, t->archivo);
        texto_estado(t, estado, sizeof estado, &atributo);
        miles(t->registros, registros, sizeof registros);
        kb_humano(t->vmrss_kb, rss, sizeof rss);

        int fila = y + 2 + i;
        escribir(fila, 1, columnas - 2, "%-3d %-7d %-*s ", i + 1, (int)t->pid,
                 ancho_archivo, archivo);

        int x_estado = 1 + 3 + 1 + 7 + 1 + ancho_archivo + 1;
        attron(atributo);
        escribir(fila, x_estado, 19, "%-19s", estado);
        attroff(atributo);
        escribir(fila, x_estado + 20, columnas - x_estado - 21, "%12s %9s", registros, rss);
    }

    if (mostrar < d->cantidad_trabajadores) {
        escribir(y + 2 + mostrar, 1, columnas - 2, "... y %d mas (ampliar la terminal)",
                 d->cantidad_trabajadores - mostrar);
    }
}

static void dibujar_tops(const DatosPanel *d, int y, int columnas, int filas_tabla) {
    const Metricas *m = d->metricas;
    const MetricaIP *ips[TOP];
    const MetricaURL *urls[TOP];
    const MetricaURL *lentas[TOP];
    int cantidad_;

    int ancho = (columnas - 2) / 3;
    int x0 = 1, x1 = 1 + ancho, x2 = 1 + 2 * ancho;

    attron(estilo(PAR_TITULO, A_BOLD));
    escribir(y, x0, ancho - 1, "TOP %d IPs", TOP);
    escribir(y, x1, ancho - 1, "TOP %d URLs SOLICITADAS", TOP);
    escribir(y, x2, columnas - x2 - 1, "TOP %d URLs LENTAS (prom.)", TOP);
    attroff(estilo(PAR_TITULO, A_BOLD));

    SELECCIONAR_TOP(ips, m->cantidad_ips, m->ips, MetricaIP, mejor_ip, 1);
    for (int i = 0; i < cantidad_ && i < filas_tabla; i++) {
        char n[32];
        miles(ips[i]->cantidad, n, sizeof n);
        escribir(y + 1 + i, x0, ancho - 1, "%2d. %-15s %*s", i + 1, ips[i]->valor,
                 ancho - 1 - 4 - 16 > 0 ? ancho - 1 - 4 - 16 : 1, n);
    }

    SELECCIONAR_TOP(urls, m->cantidad_urls, m->urls, MetricaURL, mejor_url, 1);
    for (int i = 0; i < cantidad_ && i < filas_tabla; i++) {
        char n[32], url[256];
        miles(urls[i]->cantidad, n, sizeof n);
        int ancho_url = ancho - 1 - 4 - (int)strlen(n) - 1;
        recortar(url, ancho_url > 1 ? (size_t)ancho_url + 1 : 2, urls[i]->valor);
        escribir(y + 1 + i, x1, ancho - 1, "%2d. %-*s %s", i + 1,
                 ancho_url > 1 ? ancho_url : 1, url, n);
    }

    SELECCIONAR_TOP(lentas, m->cantidad_urls, m->urls, MetricaURL, mas_lenta,
                    c_->registros_con_tiempo > 0);
    for (int i = 0; i < cantidad_ && i < filas_tabla; i++) {
        char t[24], url[256];
        snprintf(t, sizeof t, "%.3fs", promedio_url(lentas[i]));
        int ancho_total = columnas - x2 - 1;
        int ancho_url = ancho_total - 4 - (int)strlen(t) - 1;
        recortar(url, ancho_url > 1 ? (size_t)ancho_url + 1 : 2, lentas[i]->valor);
        escribir(y + 1 + i, x2, ancho_total, "%2d. %-*s %s", i + 1,
                 ancho_url > 1 ? ancho_url : 1, url, t);
    }
}

void panel_dibujar(const DatosPanel *d) {
    if (!activo || d == NULL || d->metricas == NULL) {
        return;
    }

    erase();

    int filas, columnas;
    getmaxyx(stdscr, filas, columnas);

    if (filas < 22 || columnas < 76) {
        escribir(0, 0, columnas, "LogPulse: terminal muy pequena");
        escribir(1, 0, columnas, "Minimo 76x22 (ahora %dx%d).", columnas, filas);
        escribir(2, 0, columnas, "q salir | p pausa | e CSV");
        refresh();
        return;
    }

    dibujar_titulo(d, columnas);

    /* Aviso rojo si algun trabajador murio. */
    for (int i = 0; i < d->cantidad_trabajadores; i++) {
        const PanelTrabajador *t = &d->trabajadores[i];
        if (t->estado == PANEL_TRAB_CAIDO || t->estado == PANEL_TRAB_ERROR) {
            attron(estilo(PAR_ERROR, A_BOLD | A_REVERSE));
            mvhline(1, 0, ' ', columnas);
            if (t->estado == PANEL_TRAB_CAIDO) {
                escribir(1, 1, columnas - 2, "! TRABAJADOR CAIDO: PID %d (%s) murio por la senal %d",
                         (int)t->pid, t->archivo, t->detalle);
            } else {
                escribir(1, 1, columnas - 2, "! TRABAJADOR CON ERROR: PID %d (%s) termino con codigo %d",
                         (int)t->pid, t->archivo, t->detalle);
            }
            attroff(estilo(PAR_ERROR, A_BOLD | A_REVERSE));
            break;
        }
    }

    dibujar_resumen(d, 2, 1, columnas / 2 - 2);
    dibujar_codigos(d, 2, columnas / 2, columnas - columnas / 2 - 1);

    /* Reparto de las filas que quedan entre trabajadores y tablas. */
    int y_trab = 9;
    int reservado = 1 /* ayuda */ + 1 /* mensaje */ + MAX_EVENTOS;
    int libres = filas - reservado - y_trab - 2 /* encabezados trab. */
                 - 1 /* separador */ - 1 /* titulo tablas */;
    int n_trab = d->cantidad_trabajadores;
    int filas_tabla = TOP;

    if (n_trab + filas_tabla > libres) {
        filas_tabla = libres - n_trab;
        if (filas_tabla < 3) {
            filas_tabla = 3;
            n_trab = libres - filas_tabla;
            if (n_trab < 1) {
                n_trab = 1;
            }
        }
    }

    dibujar_trabajadores(d, y_trab, columnas, n_trab);

    int filas_dibujadas_trab = (n_trab < d->cantidad_trabajadores) ? n_trab + 1 : n_trab;
    int y_tablas = y_trab + 2 + filas_dibujadas_trab + 1;
    dibujar_tops(d, y_tablas, columnas, filas_tabla);

    /* Eventos recientes. */
    int y_eventos = filas - 1 - 1 - MAX_EVENTOS;
    for (int i = 0; i < cantidad_eventos; i++) {
        escribir(y_eventos + i, 1, columnas - 2, "> %s", eventos[i]);
    }

    /* Mensaje temporal. */
    if (mensaje[0] != '\0' && time(NULL) - mensaje_desde < SEGUNDOS_MENSAJE) {
        attron(estilo(PAR_AVISO, A_BOLD));
        escribir(filas - 2, 1, columnas - 2, "%s", mensaje);
        attroff(estilo(PAR_AVISO, A_BOLD));
    }

    /* Ayuda de teclas. */
    barra_completa(filas - 1, A_REVERSE, columnas);
    escribir(filas - 1, 1, columnas - 2, "q salir | p %s | e exportar CSV%s",
             d->pausado ? "reanudar" : "pausar",
             d->finalizado ? " | procesamiento terminado: presione q para salir" : "");
    attroff(A_REVERSE);

    refresh();
}
