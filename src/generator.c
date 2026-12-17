#include "config.h"
#include "ipc_types.h"
#include "ipc_utils.h"
#include "logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <signal.h>
#include <sys/wait.h>

static volatile sig_atomic_t generator_running = 1;

static void obsluga_zakonczenia(int sig) {
    (void)sig;
    generator_running = 0;
}

int main() {
    // Ustawienie obsługi sygnału SIGINT
    struct sigaction sa = {0};
    sa.sa_handler = obsluga_zakonczenia;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    if (ipc_podlacz() == -1) {
        fprintf(stderr, "Nie można podłączyć się do IPC\n");
        exit(EXIT_FAILURE);
    }

    logger_ustaw_role("GENERATOR");
    StanMuzeumSHM *shm = ipc_pobierz_shm();
    srand((unsigned int)(time(NULL) ^ getpid()));
    
    while(generator_running && shm->symulacja_aktywna) {
        // Odstęp między kolejnymi zwiedzającymi co 2-5 minuty
        int przerwa = (rand() % 4) + 2;
        long long czas_us = (long long)przerwa * SKALA_MINUTY_US;
        struct timespec ts;
        ts.tv_sec  = czas_us / 1000000;
        ts.tv_nsec = (czas_us % 1000000) * 1000L;
        nanosleep(&ts, NULL);

        if (!generator_running || !shm->symulacja_aktywna) {
            break;
        }
        // generowanie nowych zwiedzających tylko gdy muzeum jest otwarte
        semafor_p(SEM_MUTEX_SHM);
        StatusMuzeum status = shm->status;
        semafor_v(SEM_MUTEX_SHM);
        if (status == MUZEUM_OTWARTE) {
        pid_t pid = fork();
        if (pid == 0) {
            execl(BIN_ZWIEDZAJACY_PATH, "zwiedzajacy", (char *)NULL);
            perror("Blad execl zwiedzajacy");
            exit(EXIT_FAILURE);
            }
        }
        while (waitpid(-1, NULL, WNOHANG) > 0) {}
    }
    while (wait(NULL) > 0) {}
    ipc_odlacz();
    return EXIT_SUCCESS;
}