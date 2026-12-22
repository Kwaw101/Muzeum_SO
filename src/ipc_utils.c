#include "ipc_utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/sem.h>
#include <sys/msg.h>

static int id_shm = -1;
static int id_sem = -1;
static int id_msg_kasa = -1;
static int id_msg_kontrola = -1;
static int id_msg_dyrektor = -1;
static StanMuzeumSHM *wskaznik_shm = NULL;

static key_t generuj_klucz(int id) {
    key_t klucz = ftok(IPC_FTOK_PATH, id);
    if (klucz == -1) {
        perror("Błąd generowania klucza IPC");
        exit(EXIT_FAILURE);
    }
    return klucz;
}

int ipc_utworz(int pojemnosc_N) {
    key_t klucz_shm = generuj_klucz(IPC_PROJ_SHM);
    key_t klucz_sem = generuj_klucz(IPC_PROJ_SEM);
    key_t klucz_msg_kasa = generuj_klucz(IPC_PROJ_MSG_KASA);
    key_t klucz_msg_kontrola = generuj_klucz(IPC_PROJ_MSG_KONTROLA);
    key_t klucz_msg_dyrektor = generuj_klucz(IPC_PROJ_MSG_DYREKTOR);

    if (klucz_shm == -1 || klucz_sem == -1 || klucz_msg_kasa == -1 || klucz_msg_kontrola == -1 || klucz_msg_dyrektor == -1) {
        return -1;
    }

    // Tworzenie pamięci dzielonej
    id_shm = shmget(klucz_shm, sizeof(StanMuzeumSHM), IPC_CREAT | 0600);
    if (id_shm == -1) {
        perror("Błąd tworzenia pamięci dzielonej");
        exit(EXIT_FAILURE);
    }

    wskaznik_shm = (StanMuzeumSHM *)shmat(id_shm, NULL, 0);
    if (wskaznik_shm == (void *)-1) {
        perror("Błąd podłączania pamięci dzielonej");
        exit(EXIT_FAILURE);
        return -1;
    }

    // wyczyszczenie pamięci dzielonej i wpisanie danych początkowych
    memset(wskaznik_shm, 0, sizeof(StanMuzeumSHM));
    wskaznik_shm->pojemnosc_max_N = pojemnosc_N;
    wskaznik_shm->status = MUZEUM_ZAMKNIETE;
    wskaznik_shm->symulacja_aktywna = true;
    for (int i = 0; i < LICZBA_BRAMEK_KONTROLI; i++) {
        wskaznik_shm->bramki[i].id_bramki = i;
        wskaznik_shm->bramki[i].plec = PLEC_BRAK;
    }

    //utworzenie semaforów
    id_sem = semget(klucz_sem, 6, IPC_CREAT | 0600);
    if (id_sem == -1) {
        perror("Błąd tworzenia semaforów");
        exit(EXIT_FAILURE);
        return -1;
    }
    
    // nadanie wartości początkowych semaforom
    unsigned short wartosci_startowe[SEM_COUNT];
    wartosci_startowe[SEM_MUTEX_SHM]        = 1;                  // 1 = pamięć wolna
    wartosci_startowe[SEM_MUTEX_LOG]        = 1;                  // 1 = plik logów wolny
    wartosci_startowe[SEM_WOLNE_MIEJSCA_N]  = pojemnosc_N;        // N wolnych miejsc w muzeum
    wartosci_startowe[SEM_BRAMKA_0]         = MAX_OSOB_NA_BRAMCE; // 3 miejsca na bramce 0
    wartosci_startowe[SEM_BRAMKA_1]         = MAX_OSOB_NA_BRAMCE; // 3 miejsca na bramce 1
    wartosci_startowe[SEM_KOLEJKA_KONTROLI] = 1;                  // 1 = dostęp do kolejki

    union semun arg;
    arg.array = wartosci_startowe;
    if (semctl(id_sem, 0, SETALL, arg) == -1) {
        perror("Błąd ustawiania wartości początkowych semaforów");
        exit(EXIT_FAILURE);
        return -1;
    }

    // utworzenie kolejek komunikatów

    id_msg_kasa     = msgget(klucz_msg_kasa, IPC_CREAT | 0600);
    id_msg_kontrola = msgget(klucz_msg_kontrola, IPC_CREAT | 0600);
    id_msg_dyrektor = msgget(klucz_msg_dyrektor, IPC_CREAT | 0600);

    if (id_msg_kasa == -1 || id_msg_kontrola == -1 || id_msg_dyrektor == -1) {
        perror("Blad msgget");
        return -1;
    }

    return 0;
}

int ipc_podlacz(void) {
    key_t klucz_shm = generuj_klucz(IPC_PROJ_SHM);
    key_t klucz_sem = generuj_klucz(IPC_PROJ_SEM);
    key_t klucz_msg_kasa = generuj_klucz(IPC_PROJ_MSG_KASA);
    key_t klucz_msg_kontrola = generuj_klucz(IPC_PROJ_MSG_KONTROLA);
    key_t klucz_msg_dyrektor = generuj_klucz(IPC_PROJ_MSG_DYREKTOR);

    if (klucz_shm == -1 || klucz_sem == -1 || klucz_msg_kasa == -1 || klucz_msg_kontrola == -1 || klucz_msg_dyrektor == -1) {
        return -1;
    }

    id_shm = shmget(klucz_shm, sizeof(StanMuzeumSHM), 0600);
    if (id_shm == -1) {
        perror("Błąd podłączania pamięci dzielonej");
        return -1;
    }

    wskaznik_shm = (StanMuzeumSHM *)shmat(id_shm, NULL, 0);
    if (wskaznik_shm == (void *)-1) {
        perror("Błąd podłączania pamięci dzielonej");
        return -1;
    }

    id_sem = semget(klucz_sem, SEM_COUNT, 0600);
    if (id_sem == -1) {
        perror("Błąd podłączania semaforów");
        return -1;
    }

    id_msg_kasa = msgget(klucz_msg_kasa, 0600);
    id_msg_kontrola = msgget(klucz_msg_kontrola, 0600);
    id_msg_dyrektor = msgget(klucz_msg_dyrektor, 0600);

    if (id_sem == -1 || id_msg_kasa == -1 || id_msg_kontrola == -1 || id_msg_dyrektor == -1) {
        perror("Blad msgget");
        return -1;
    }

    return 0;
}

void ipc_odlacz(void) {
    if (wskaznik_shm != NULL) {
        shmdt(wskaznik_shm);
        wskaznik_shm = NULL;
    }
}

void ipc_usun(void) {
    ipc_odlacz();

    if (id_shm != -1)           shmctl(id_shm, IPC_RMID, NULL);
    if (id_sem != -1)           semctl(id_sem, 0, IPC_RMID);
    if (id_msg_kasa != -1)      msgctl(id_msg_kasa, IPC_RMID, NULL);
    if (id_msg_kontrola != -1)  msgctl(id_msg_kontrola, IPC_RMID, NULL);
    if (id_msg_dyrektor != -1)  msgctl(id_msg_dyrektor, IPC_RMID, NULL);
}

// Gettery, dzięki którym inne pliki mają łatwy dostęp do zasobów
StanMuzeumSHM* ipc_pobierz_shm(void)           { return wskaznik_shm; }
int ipc_pobierz_kolejke_kasy(void)             { return id_msg_kasa; }
int ipc_pobierz_kolejke_kontroli(void)         { return id_msg_kontrola; }
int ipc_pobierz_kolejke_dyrektora(void)        { return id_msg_dyrektor; }

int semafor_p(SemIndex nr_semafora) {
    struct sembuf operacja;
    operacja.sem_num = nr_semafora;
    operacja.sem_op  = -1;
    operacja.sem_flg = 0;

    while (semop(id_sem, &operacja, 1) == -1) {
        // Jeśli w trakcie czekania przyszedł sygnał (np. od dyrektora), czekaj dalej
        if (errno == EINTR) {
            continue;
        }
        return -1;
    }
    return 0;
}

int semafor_v(SemIndex nr_semafora) {
    struct sembuf operacja;
    operacja.sem_num = nr_semafora;
    operacja.sem_op  = 1;
    operacja.sem_flg = 0;

    while (semop(id_sem, &operacja, 1) == -1) {
        if (errno == EINTR) {
            continue;
        }
        return -1;
    }
    return 0;
}

int semafor_p_ile(SemIndex nr_semafora, int ile) {
    if (ile <= 0) {
        return 0;
    }
    struct sembuf operacja;
    operacja.sem_num = nr_semafora;
    operacja.sem_op  = (short)(-ile);
    operacja.sem_flg = 0;

    while (semop(id_sem, &operacja, 1) == -1) {
        if (errno == EINTR) {
            continue;
        }
        return -1;
    }
    return 0;
}

int semafor_v_ile(SemIndex nr_semafora, int ile) {
    if (ile <= 0) {
        return 0;
    }
    struct sembuf operacja;
    operacja.sem_num = nr_semafora;
    operacja.sem_op  = (short)ile;
    operacja.sem_flg = 0;

    while (semop(id_sem, &operacja, 1) == -1) {
        if (errno == EINTR) {
            continue;
        }
        return -1;
    }
    return 0;
}