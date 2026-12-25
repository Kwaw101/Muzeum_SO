#include "config.h"
#include "ipc_types.h"
#include "ipc_utils.h"
#include "logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sys/wait.h>
#include <sys/msg.h>
#include <sys/timerfd.h>

static volatile sig_atomic_t zakoncz = 0;

static void obsluga_sigint(int sig) {
    (void)sig;
    zakoncz = 1;
}

// asynchroniczne oczyszczanie procesów potomnych, aby uniknąć zombie
static void obsluga_sigchld(int sig) {
    (void)sig;
    int zapisane_errno = errno;
    while (waitpid(-1, NULL, WNOHANG) > 0) {}
    errno = zapisane_errno;
}

static bool swieto(int miesiac, int dzien) {
    return (miesiac == 1 && dzien == 1) || (miesiac == 5 && dzien == 1) || (miesiac == 12 && dzien == 25);
}

static bool pierwszy_piatek(int miesiac, int dzien, DzienTygodnia dzien_tygodnia) {
    if (miesiac == 7 || miesiac == 8) {
        return false; // wakacje, brak pierwszego piątku
    }
    return dzien_tygodnia == DZIEN_PIATEK && dzien <= 7;
}

static void kalendarz(StanMuzeumSHM *shm) {
    struct tm data = {0};
    data.tm_year = shm->rok - 1900;
    data.tm_mon = shm->miesiac - 1;
    data.tm_mday = shm->dzien_miesiaca;
    data.tm_isdst = -1;
    mktime(&data); // Normalizacja struktury tm (time)
    
    shm->rok = data.tm_year + 1900;
    shm->miesiac = data.tm_mon + 1;
    shm->dzien_miesiaca = data.tm_mday;
    shm->dzien_tygodnia = (DzienTygodnia)data.tm_wday;
    shm->czy_pierwszy_piatek = pierwszy_piatek(shm->miesiac, shm->dzien_miesiaca, shm->dzien_tygodnia);
}

static pid_t uruchom_proces(const char *sciezka, const char *nazwa_programu) {
    pid_t pid = fork();
    if (pid == -1) {
        perror("Blad fork");
        exit(EXIT_FAILURE);
    }
    if (pid == 0) {
        execl(sciezka, nazwa_programu, (char *)NULL);
        perror("Blad execl");
        exit(EXIT_FAILURE);
    }
    return pid;
}

int main(int argc, char* argv[]) {
    int pojemnosc_n = DOMYSLNA_POJEMNOSC_N; // Domyślna pojemność muzeum
    if (argc > 1 && atoi(argv[1]) > 0) {
        pojemnosc_n = atoi(argv[1]);
    }

    //rerjestracja obsługi sygnałów SIGINT i SIGCHLD
    struct sigaction sa_int = {0};
    sa_int.sa_handler = obsluga_sigint;
    sigaction(SIGINT, &sa_int, NULL);

    struct sigaction sa_chld = {0};
    sa_chld.sa_handler = obsluga_sigchld;
    sa_chld.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    sigaction(SIGCHLD, &sa_chld, NULL);

    struct sigaction sa = {0};
    sa.sa_handler = obsluga_sigint;
    sigaction(SIGINT, &sa, NULL);

    if (ipc_utworz(pojemnosc_n) == -1) {
        fprintf(stderr, "Nie można utworzyć IPC\n");
        exit(EXIT_FAILURE);
    }

    logger_ustaw_role("DYREKTOR");
    StanMuzeumSHM *shm = ipc_pobierz_shm();

    semafor_p(SEM_MUTEX_SHM);
    shm->pid_dyrektora = getpid();
    shm->rok = 2026;
    shm->miesiac = 4;
    shm->dzien_miesiaca = 30;
    shm->minuta_dnia = 8 * 60 + 50; // 8:50
    kalendarz(shm);
    semafor_v(SEM_MUTEX_SHM);

    log_zdarzenie("Dyrektor uruchamia muzeum (%d.%d.%d) z pojemnością %d osób", 
        shm->dzien_miesiaca, shm->miesiac, shm->rok,pojemnosc_n);
   
    // Uruchomienie procesów kasjera, technicznego i generatora zwiedzających
    pid_t pid_kasjer = uruchom_proces(BIN_KASJER_PATH, "kasjer");
    pid_t pid_techniczny = uruchom_proces(BIN_TECHNICZNY_PATH, "techniczny");
    pid_t pid_generator  = uruchom_proces(BIN_GENERATOR_PATH, "generator");

    semafor_p(SEM_MUTEX_SHM);
    shm->pid_kasjera = pid_kasjer;
    shm->pid_technicznego = pid_techniczny;
    semafor_v(SEM_MUTEX_SHM);

    // konfiguracja zegara jądra
    int timer_fd = timerfd_create(CLOCK_MONOTONIC, 0);
    if (timer_fd == -1) {
        perror("Blad timerfd_create");
        ipc_usun();
        return EXIT_FAILURE;
    }

    struct itimerspec interwal = {0};
    interwal.it_value.tv_sec  = SKALA_MINUTY_US / 1000000;
    interwal.it_value.tv_nsec = (SKALA_MINUTY_US % 1000000) * 1000L;
    interwal.it_interval      = interwal.it_value;

    if (timerfd_settime(timer_fd, 0, &interwal, NULL) == -1) {
        perror("Blad timerfd_settime");
        close(timer_fd);
        ipc_usun();
        return EXIT_FAILURE;
    }

    while (!zakoncz) {
        uint64_t liczba_taktow = 0;
        ssize_t odebrano = read(timer_fd, &liczba_taktow, sizeof(liczba_taktow));
        if (odebrano == -1) {
            if (errno == EINTR) {
                continue; // Przerwanie przez sygnał
            }
            perror("Blad read timerfd");
            break;
        }
        semafor_p(SEM_MUTEX_SHM);
         for (uint64_t t = 0; t < liczba_taktow; t++) {
            shm->minuta_dnia++;

            if (shm->minuta_dnia >= 24 * 60) {
                shm->minuta_dnia = 0;
                shm->dzien_miesiaca++;
                kalendarz(shm);
                log_zdarzenie("Nowy dzien: %02d.%02d.%04d (dzien tyg: %d).",
                              shm->dzien_miesiaca, shm->miesiac, shm->rok, shm->dzien_tygodnia);
            }

            int min = shm->minuta_dnia;
            bool zamkniete_dzis = (shm->dzien_tygodnia == DZIEN_WTOREK) || swieto(shm->miesiac, shm->dzien_miesiaca);

            if (zamkniete_dzis) {
                if (shm->status != MUZEUM_ZAMKNIETE) {
                    shm->status = MUZEUM_ZAMKNIETE;
                    log_zdarzenie("Muzeum dzis ZAMKNIETE (wtorek lub swieto).");
                }
            } else if (shm->status != MUZEUM_EWAKUACJA) {
                int godz_zamkniecia = GODZINA_ZAMKNIECIA_ZWYKLA;
                if (shm->dzien_tygodnia == DZIEN_SRODA || shm->dzien_tygodnia == DZIEN_PIATEK) {
                    godz_zamkniecia = GODZINA_ZAMKNIECIA_NOKTURN;
                }
                if (shm->czy_pierwszy_piatek) {
                    godz_zamkniecia = DARMOWY_PIATEK_KONIEC_MIN;
                }

                if (min == GODZINA_OTWARCIA_MIN) {
                    shm->status = MUZEUM_OTWARTE;
                    log_zdarzenie("Otwieramy muzeum dla zwiedzajacych!");
                } else if (min == godz_zamkniecia - MINUTY_OPUSZCZANIA_SAL) {
                    shm->status = MUZEUM_ZAMYKANIE_SAL;
                    log_zdarzenie("30 minut do zamkniecia - opuszczanie sal.");
                } else if (min == godz_zamkniecia) {
                    shm->status = MUZEUM_ZAMKNIETE;
                    log_zdarzenie("Koniec godzin otwarcia - zamknięcie muzeum.");
                }
            }
        }

        semafor_v(SEM_MUTEX_SHM);
    }

    close(timer_fd);
    log_zdarzenie("Zamykanie symulacji i sprzatanie zasobow IPC...");

    semafor_p(SEM_MUTEX_SHM);
    shm->symulacja_aktywna = false;
    shm->status = MUZEUM_ZAMKNIETE;
    semafor_v(SEM_MUTEX_SHM);

    struct sigaction sa_dfl = {0};
    sa_dfl.sa_handler = SIG_DFL;
    sigaction(SIGCHLD, &sa_dfl, NULL);

    if (pid_generator > 0) {
        kill(pid_generator, SIGTERM);
        waitpid(pid_generator, NULL, 0); // proces czeka aż wszyscy zwiedzający wyjdą
    }
    if (pid_kasjer > 0)     kill(pid_kasjer, SIGTERM);
    if (pid_techniczny > 0) kill(pid_techniczny, SIGTERM);
    while (wait(NULL) > 0) {}

    while (wait(NULL) > 0) {}

    ipc_usun();
    printf("Symulacja poprawnie zakończona. Zasoby IPC usuniete.\n");
    return EXIT_SUCCESS;
}