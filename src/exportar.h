#ifndef EXPORTAR_H
#define EXPORTAR_H

#include <stddef.h>
#include "metricas.h"

/*
 * Exporta las metricas a un archivo CSV con columnas:
 *     seccion,posicion,clave,valor
 *
 * - ruta:     archivo de salida. Se escribe primero en "<ruta>.tmp" y luego se
 *             renombra con rename(), asi nunca queda un CSV a medias.
 * - segundos: tiempo transcurrido, para calcular peticiones por segundo.
 *
 * Devuelve 0 si todo salio bien y -1 si hubo error (errno queda establecido).
 */
int exportar_csv(const Metricas *metricas, double segundos, const char *ruta);

/*
 * Escribe en 'destino' un nombre del tipo "metricas_AAAAMMDD_HHMMSS.csv".
 * Es el nombre que se usa cuando el usuario presiona la tecla 'e'.
 */
void exportar_nombre_por_defecto(char *destino, size_t capacidad);

#endif
