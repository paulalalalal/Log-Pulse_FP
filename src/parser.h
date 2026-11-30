#ifndef PARSER_H
#define PARSER_H

typedef struct {
    char ip[46];
    char fecha[40];
    char metodo[10];
    char url[256];
    int estado;
    long bytes;
    double tiempo_respuesta;
    int tiene_tiempo;
} Registro;

int parsear_linea(const char *linea, Registro *registro);

#endif
