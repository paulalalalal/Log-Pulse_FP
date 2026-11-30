CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -pthread

SRC = src/loggen.c
BIN = bin/loggen

.PHONY: all clean run gen

# Compila el generador de registros.
all: $(BIN)

# Construye el ejecutable.
$(BIN): $(SRC)
	mkdir -p bin
	$(CC) $(CFLAGS) $(SRC) -o $(BIN)

# Ejecuta el generador continuamente a 10 registros por segundo.
run: all
	./$(BIN) -r 10 --rotar

# Genera un archivo de un millón de registros.
gen: all
	mkdir -p logs
	./$(BIN) -r 0 -n 1000000 logs/prueba.log

# Elimina ejecutables y archivos de prueba generados.
clean:
	rm -f $(BIN) logs/prueba.log logs/access.log*
