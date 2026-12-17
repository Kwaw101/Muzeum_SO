#include "logger.h"
#include "ipc_utils.h"
#include <stdio.h>
#include <stdarg.h>
#include <unistd.h>

static char rola[32] = "BRAK_ROLI"; // Domyślna rola procesu

void logger_ustaw_role(const char *nazwa_roli) {
    snprintf(rola, sizeof(rola), "%s", nazwa_roli);
}

void log_zdarzenie(const char *format, ...) {
    va_list args_plik, args_ekran;
    va_start(args_plik, format);
    va_copy(args_ekran, args_plik);

    bool zablokowano = (semafor_p(SEM_MUTEX_LOG) == 0);
    
    // Logowanie do pliku symulacja.log
    FILE *log_file = fopen(LOG_SYMULACJA_PATH, "a");
    if (log_file) {
        fprintf(log_file, "[%s] ", rola);
        vfprintf(log_file, format, args_plik);
        fprintf(log_file, "\n");
        fclose(log_file);
    }
    
    // Logowanie na ekran
    printf("[%s] ", rola);
    vprintf(format, args_ekran);
    printf("\n");
    fflush(stdout);

    if (zablokowano) {
        semafor_v(SEM_MUTEX_LOG);
    }

    va_end(args_ekran);
    va_end(args_plik);
}

void log_raport_kasy(const char *format, ...) {
    va_list args;
    va_start(args, format);
    
    bool zablokowano = (semafor_p(SEM_MUTEX_LOG) == 0);
    
    // Logowanie do pliku raport_kasy.txt
    FILE *raport_file = fopen(LOG_RAPORT_KASY_PATH, "a");
    if (raport_file) {
        fprintf(raport_file, "[%s] ", rola);
        vfprintf(raport_file, format, args);
        fprintf(raport_file, "\n");
        fclose(raport_file);
    }
    
    if (zablokowano) {
        semafor_v(SEM_MUTEX_LOG);
    }

    va_end(args);
}