#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "parser.h"

int parsear_linea(const char *linea, Registro *registro) {
    char metodo[10];
    char url_completa[256];
    char protocolo[20];
    char fecha[40];
    char ip[46];
    char extra[256];
    int estado;
    long bytes;
    double tiempo;
    int campos;

    if (linea == NULL || registro == NULL) {
        return 0;
    }

    campos = sscanf(linea,
        "%45s - - [%39[^]]] \"%9s %255s %19[^\"]\" %d %ld \"%255[^\"]\" \"%255[^\"]\" %lf",
        ip, fecha, metodo, url_completa, protocolo,
        &estado, &bytes, extra, extra, &tiempo);

    if (campos < 9) {
    return 0;
	}

	if (estado < 100 || estado > 599) {
    return 0;
	}

	if (bytes < 0) {
    return 0;
	}

	if (campos == 10 && tiempo < 0) {
    return 0;
	}

    snprintf(registro->ip, sizeof(registro->ip), "%s", ip);
    snprintf(registro->fecha, sizeof(registro->fecha), "%s", fecha);
    snprintf(registro->metodo, sizeof(registro->metodo), "%s", metodo);

    char *parametros = strchr(url_completa, '?');

    if (parametros != NULL) {
        *parametros = '\0';
    }

    snprintf(registro->url, sizeof(registro->url), "%s", url_completa);

    registro->estado = estado;
    registro->bytes = bytes;
    registro->tiene_tiempo = (campos == 10);
    registro->tiempo_respuesta = registro->tiene_tiempo ? tiempo : 0.0;

    return 1;
}
