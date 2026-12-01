
CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -pthread

BIN_DIR = bin

LOGGEN_SRC = src/loggen.c
LOGGEN_BIN = $(BIN_DIR)/loggen

ANALIZADOR_SRC = src/coordinador.c src/analizador.c src/parser.c src/metricas.c src/buffer.c src/ipc.c src/exportar.c src/lector.c src/memoria.c src/panel.c
ANALIZADOR_BIN = $(BIN_DIR)/analizador

BENCH_SRC = src/bench_io.c src/lector.c src/memoria.c
BENCH_BIN = $(BIN_DIR)/bench_io

.PHONY: all clean run gen analizar medir

# Compila los programas.
all: $(LOGGEN_BIN) $(ANALIZADOR_BIN) $(BENCH_BIN) logpulse

# Compila el generador.
$(LOGGEN_BIN): $(LOGGEN_SRC)
	mkdir -p $(BIN_DIR)
	$(CC) $(CFLAGS) $(LOGGEN_SRC) -o $(LOGGEN_BIN)

# Compila el analizador.
$(ANALIZADOR_BIN): $(ANALIZADOR_SRC) src/parser.h src/metricas.h src/buffer.h src/ipc.h src/analizador.h src/exportar.h src/lector.h src/memoria.h src/panel.h
	mkdir -p $(BIN_DIR)
	$(CC) $(CFLAGS) -Isrc $(ANALIZADOR_SRC) -o $(ANALIZADOR_BIN) -lncurses

# Compila la herramienta de medicion mmap() contra read().
$(BENCH_BIN): $(BENCH_SRC) src/lector.h src/memoria.h
	mkdir -p $(BIN_DIR)
	$(CC) $(CFLAGS) -Isrc $(BENCH_SRC) -o $(BENCH_BIN)

# Compara mmap() contra read() (tiempo, fallos de pagina y memoria residente).
medir: $(BENCH_BIN)
	./scripts/medir_io.sh logs/prueba.log 5

# Ejecuta el generador.
run: $(LOGGEN_BIN)
	./$(LOGGEN_BIN) -r 10 --rotar

# Genera un millón de registros.
gen: $(LOGGEN_BIN)
	mkdir -p logs
	./$(LOGGEN_BIN) -r 0 -n 1000000 logs/prueba.log

# Analiza un archivo de registros.
analizar: $(ANALIZADOR_BIN)
	./$(ANALIZADOR_BIN) logs/prueba.log

# Elimina ejecutables y archivos de prueba.
clean:
	rm -f $(LOGGEN_BIN) $(ANALIZADOR_BIN) logpulse logs/prueba.log logs/access.log*

logpulse: $(ANALIZADOR_BIN)
	ln -sf $(ANALIZADOR_BIN) logpulse
