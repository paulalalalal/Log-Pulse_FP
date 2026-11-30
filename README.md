Proyecto final SO Log Pulse
ACTUALMENTE *TURNO 1*
El repositorio contiene:
- Makefile con `all`, `clean`, `run` y `gen`.
- Generador de registros `loggen.c`, con velocidad configurable mediante `-r` y rotación mediante `--rotar`.
- Parser para el formato combinado Apache/Nginx.
- Estructuras y funciones de métricas.
- Analizador independiente para probar los registros.

Pruebas realizadas:
- Compilación sin advertencias.
- Generación de exactamente 1.000.000 de líneas.
- Verificación del formato y del tiempo de respuesta al final de cada registro.
- Prueba de generación a 10 registros por segundo.
- Rotación de archivos y finalización con Ctrl+C.

Repositorio: https://github.com/paulalalalal/Log-Pulse_FP
Documento con ss de los comandos para pdf https://udistritaleduco-my.sharepoint.com/:w:/g/personal/pchurtador_udistrital_edu_co/IQA9N22xMamxQZK1RayLFJEoAa5g3YGtmFGHOEELtatnxiE?e=iESFQj 
lo pueden editar para ir haciendo el informe final.

