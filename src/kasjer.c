#include "config.h"
#include "ipc_types.h"
#include "ipc_utils.h"
#include "logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <errno.h>
#include <signal.h>
#include <sys/msg.h>

static volatile sig_atomic_t dzialaj = 1;

static void zakoncz(int sig) {
    (void)sig;
    dzialaj = 0;
}

static void zakup(StanMuzeumSHM *shm, KomunikatKasa *msg) {
    msg->czy_zaakceptowano = false;
    msg->powod_odrzucenia = ODRZUCENIE_BRAK;
    msg->przyznany_bilet = BILET_BRAK;
    msg->kwota_pln = 0;

    if (shm->status != MUZEUM_OTWARTE) {
        msg->powod_odrzucenia = ODRZUCENIE_MUZEUM_ZAMKNIETE;
        shm->odrzuceni_w_kasie++;
        return;
    }

    if (msg->wiek < WIEK_WYMAGANY_OPIEKUN && msg->pid_opiekuna == 0) {
        msg->powod_odrzucenia = ODRZUCENIE_BRAK_OPIEKUNA;
        shm->odrzuceni_w_kasie++;
        return;
    }

    bool darmowy_piatek = shm->czy_pierwszy_piatek && (shm->minuta_dnia >= DARMOWY_PIATEK_START_MIN) && (shm->minuta_dnia < DARMOWY_PIATEK_KONIEC_MIN);

    if (darmowy_piatek) {
        if(!msg->ma_rezerwacje_online) {
            msg->powod_odrzucenia = ODRZUCENIE_BRAK_REZERWACJI_ONLINE;
            shm->odrzuceni_w_kasie++;
            return;
        }
        msg->przyznany_bilet = BILET_DARMOWY_PIERWSZY_PIATEK;
        msg->czy_zaakceptowano = true;
        shm->wydane_bilety_darmowe += msg->liczba_osob;
        return;
    }

    bool uprawniony_Wiek = (msg->wiek < WIEK_DARMOWY_OGOLNY) || (msg->czy_eog && msg->wiek < WIEK_DARMOWY_EOG);

    if (uprawniony_Wiek || msg->ma_rezerwacje_online) {
        if (!msg->ma_rezerwacje_online) {
            msg->powod_odrzucenia = ODRZUCENIE_BRAK_REZERWACJI_ONLINE;
            shm->odrzuceni_w_kasie++;
            return;
        }
        msg->przyznany_bilet = BILET_DARMOWY_REZERWACJA;
        msg->czy_zaakceptowano = true;
        shm->wydane_bilety_darmowe += msg->liczba_osob;
        return;
    }

    msg->czy_zaakceptowano = true;
    if (shm->dostepne_bilety_z_zwrotow > 0)
        shm->dostepne_bilety_z_zwrotow--;
    
    bool z_dzieckiem = (msg->liczba_osob == 2 && msg->pid_opiekuna == msg->pid_zwiedzajacego);
    int platnych_osob = z_dzieckiem ? 1 : msg->liczba_osob;
    if (z_dzieckiem) {
        shm->wydane_bilety_darmowe += 1; // dziecko < 10 lat z rodzicem
    }
    if (msg->czy_eog) {
        msg->przyznany_bilet = BILET_PLATNY_EOG;
        msg->kwota_pln = platnych_osob * CENA_BILETU_EOG_PLN;
        shm->sprzedane_bilety_eog += platnych_osob;
    } else {
        msg->przyznany_bilet = BILET_PLATNY_POZA_EOG;
        msg->kwota_pln = platnych_osob * CENA_BILETU_POZA_EOG_PLN;
        shm->sprzedane_bilety_poza_eog += platnych_osob;
    }
    shm->utarg_pln += msg->kwota_pln;
}
int main(void) {
    struct sigaction sa = {0};
    sa.sa_handler = zakoncz;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    if(ipc_podlacz() == -1) {
        fprintf(stderr, "Nie mozna podlaczyc do pamieci wspoldzielonej.\n");
        return EXIT_FAILURE;
    }

    logger_ustaw_role("KASJER");
    StanMuzeumSHM *shm = ipc_pobierz_shm();
    int kolejka_kasy = ipc_pobierz_kolejke_kasy();

    log_zdarzenie("Otwarcie kasy.");

    KomunikatKasa msg;
    while(dzialaj && shm->symulacja_aktywna) {
        ssize_t odebrano = msgrcv(kolejka_kasy, &msg, sizeof(KomunikatKasa) - sizeof(long), -2, 0);
        if (odebrano == -1) {
            if (errno == EINTR) {
                continue; // Przerwanie przez sygnał
            }
            break;
        }

        semafor_p(SEM_MUTEX_SHM);

        if (msg.mtype == MSG_KASA_ZAKUP_REQ) {
            zakup(shm, &msg);
            if (msg.czy_zaakceptowano) {
                log_zdarzenie("Wydano bilet dla PID: %d (kwota: %d PLN, liczba osób: %d).",
                              msg.pid_zwiedzajacego, msg.kwota_pln, msg.liczba_osob);
            } else {
                log_zdarzenie("Odrzucenie w kasie dla PID: %d (powod: %d).",
                              msg.pid_zwiedzajacego, msg.powod_odrzucenia);
            }
        } else if (msg.mtype == MSG_KASA_ZWROT_REQ) {
            if (msg.powod_odrzucenia == ODRZUCENIE_ZA_DUZY_BAGAZ && msg.kwota_pln > 0) {
                shm->utarg_pln -= msg.kwota_pln;
                shm->zwrocone_bilety_bagaz += msg.liczba_osob;
                shm->dostepne_bilety_z_zwrotow += msg.liczba_osob;
                msg.czy_zaakceptowano = true;
                log_zdarzenie("Zwrot %d PLN dla PID: %d. Bilet wraca do puli.",
                              msg.kwota_pln, msg.pid_zwiedzajacego);
            } else {
                msg.czy_zaakceptowano = false;
            }
        }

        semafor_v(SEM_MUTEX_SHM);
        msg.mtype = msg.pid_zwiedzajacego;
        msgsnd(kolejka_kasy, &msg, sizeof(KomunikatKasa) - sizeof(long), 0);
    }

    semafor_p(SEM_MUTEX_SHM);
    log_raport_kasy("\t\tRaport kasy:\n"
                    "Sprzedane bilety EOG: %d\n"
                    "Sprzedane bilety poza EOG: %d\n"
                    "Wydane bilety darmowe: %d\n"
                    "Zwrocone bilety za bagaz: %d\n"
                    "Dostepne bilety z zwrotow: %d\n"
                    "Utarg PLN: %ld\n"
                    "Odrzuceni w kasie: %d\n",
                    shm->sprzedane_bilety_eog,
                    shm->sprzedane_bilety_poza_eog,
                    shm->wydane_bilety_darmowe,
                    shm->zwrocone_bilety_bagaz,
                    shm->dostepne_bilety_z_zwrotow,
                    shm->utarg_pln,
                    shm->odrzuceni_w_kasie);

    semafor_v(SEM_MUTEX_SHM);
    log_zdarzenie("Zamkniecie kasy.");
    ipc_odlacz();
    exit(EXIT_SUCCESS);    
}