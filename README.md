*Proyecto final SO Log Pulse*



LogPulse es un analizador concurrente de logs de servidor web (formato combinado de Apache y Nginx), escrito en C11 con la API POSIX para Linux. Un proceso coordinador crea con fork() un proceso trabajador por archivo; cada trabajador usa un hilo lector, N hilos parseadores y un hilo publicador, conectados por un búfer circular acotado con mutex y variables de condición. Los trabajadores publican sus métricas en memoria compartida protegida por un semáforo POSIX y avisan su estado por una tubería. El modo lote lee con mmap(); el modo vivo sigue el archivo con inotify y detecta la rotación por cambio de inodo. El panel ncurses se refresca dos veces por segundo y atiende las teclas q, p y e (exportar CSV), y maneja las señales del sistema. Con un millón de líneas, en una máquina de 16 núcleos, el sistema procesa unas 240 000 líneas por segundo con 4 u 8 hilos y deja de escalar por la sección crítica de las métricas. Con el archivo en caché, mmap() fue 22 % más rápido que read(), pero mantiene 108 MB residentes frente a 1,8 MB. Valgrind y ThreadSanitizer no reportan errores en las pruebas realizadas.

Repositorio: https://github.com/paulalalalal/Log-Pulse_FP
Documento de pruebas en Ubuntu https://udistritaleduco-my.sharepoint.com/:w:/g/personal/pchurtador_udistrital_edu_co/IQA9N22xMamxQZK1RayLFJEoAa5g3YGtmFGHOEELtatnxiE?e=iESFQj 

