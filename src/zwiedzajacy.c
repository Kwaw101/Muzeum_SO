#include "config.h"
#include "ipc_types.h"
#include "ipc_utils.h"
#include "logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <sys/msg.h>
#include <time.h>

// funckja podająca czas zamknięcia muzeum, wykorzystywana do obliczania czasu zwiedzania, jednego zwiedzającego
static int pobierz_czas_zamkniecia(const StanMuzeumSHM *shm) {
    if (shm->czy_pierwszy_piatek) {
        return DARMOWY_PIATEK_KONIEC_MIN; // 21:45 (1305 min)
    }
    if (shm->dzien_tygodnia == DZIEN_SRODA || shm->dzien_tygodnia == DZIEN_PIATEK) {
        return GODZINA_ZAMKNIECIA_NOKTURN; // 21:00 (1260 min)
    }
    return GODZINA_ZAMKNIECIA_ZWYKLA;     // 18:00 (1080 min)
}

int main(void) {
    if (ipc_podlacz() == -1) {
        return EXIT_FAILURE;
    }
    logger_ustaw_role("ZWIEDZAJACY");
    StanMuzeumSHM *shm = ipc_pobierz_shm();
    int kolejka_kasy = ipc_pobierz_kolejke_kasy();

    // unikalne ziarno dla każdego zwiedzającego
    srand((unsigned int)(time(NULL) ^ getpid()));
    int wiek = WIEK_WYMAGANY_OPIEKUN + (rand() % (WIEK_MAX - WIEK_WYMAGANY_OPIEKUN + 1));
    bool czy_eog = (rand() % 2) == 0; // losowo EOG lub poza EOG
    bool rezerwacja_online = (rand() % 100) < PROCENT_REZERWACJI_ONLINE; // losowo rezerwacja online

    if (wiek < WIEK_DARMOWY_OGOLNY || (czy_eog && wiek < WIEK_DARMOWY_EOG)) {
        // jeśli osoba ma wejście darmowe, losowanie czy ma rezerwację online
        rezerwacja_online = (rand() % 100) < 85; // 15% szans na brak rezerwacji online
    }

    // losowanie czy zwiedzajacy ma bagaż i jego wymiary
    int bagaz_dl = 0, bagaz_sz = 0, bagaz_wys = 0;
    bool ma_bagaz = (rand() % 100) < PROCENT_Z_BAGAZEM;

    if (ma_bagaz) {
        bagaz_dl  = 20 + (rand() % (BAGAZ_MAX_DLUGOSC_CM - 19));   /* 20..55 */
        bagaz_sz  = 15 + (rand() % (BAGAZ_MAX_SZEROKOSC_CM - 14)); /* 15..35 */
        bagaz_wys = 10 + (rand() % (BAGAZ_MAX_WYSOKOSC_CM - 9));   /* 10..20 */

        if ((rand() % 100) < PROCENT_BAGAZ_ZA_DUZY) {
            int ktory = rand() % 3;
            if (ktory == 0) {
                bagaz_dl  = BAGAZ_MAX_DLUGOSC_CM + 1 + (rand() % 15);
            } else if (ktory == 1) {
                bagaz_sz  = BAGAZ_MAX_SZEROKOSC_CM + 1 + (rand() % 10);
            } else {
                bagaz_wys = BAGAZ_MAX_WYSOKOSC_CM + 1 + (rand() % 10);
            }
        }
    }

    semafor_p(SEM_MUTEX_SHM);
    bool otwarte = shm->symulacja_aktywna && (shm->status == MUZEUM_OTWARTE);
    semafor_v(SEM_MUTEX_SHM);

    if (!otwarte) {
        log_zdarzenie("Muzeum zamkniete, zwiedzajacy odchodzi (wiek: %d, EOG: %s).",
                      wiek, czy_eog ? "TAK" : "NIE");
        ipc_odlacz();
        return EXIT_SUCCESS;
    }

    // Zajęcie 1 miejsca z puli N przed kasą
    if (semafor_p(SEM_WOLNE_MIEJSCA_N) == -1) {
        ipc_odlacz();
        return EXIT_FAILURE;
    }

    // Ponowne sprawdzenie: muzeum mogło się zamknąć w trakcie czekania
    semafor_p(SEM_MUTEX_SHM);
    otwarte = shm->symulacja_aktywna && (shm->status == MUZEUM_OTWARTE);
    semafor_v(SEM_MUTEX_SHM);

    if (!otwarte) {
        semafor_v(SEM_WOLNE_MIEJSCA_N);
        log_zdarzenie("Zamknięto muzeum podczas czekania w kolejce przed kasa.");
        ipc_odlacz();
        return EXIT_SUCCESS;
    }

    // Zakup biletu w kasie
    KomunikatKasa msg = {0};
    msg.mtype = MSG_KASA_ZAKUP_REQ;
    msg.pid_zwiedzajacego = getpid();
    msg.pid_opiekuna = 0; // brak opiekuna w tym etapie
    msg.liczba_osob = 1;
    msg.wiek = wiek;
    msg.czy_eog = czy_eog;
    msg.ma_rezerwacje_online = rezerwacja_online;

    if (msgsnd(kolejka_kasy, &msg, sizeof(KomunikatKasa) - sizeof(long), 0) == -1) {
        perror("Blad wysylania komunikatu do kolejki kasy");
        semafor_v(SEM_WOLNE_MIEJSCA_N);
        ipc_odlacz();
        return EXIT_FAILURE;
    }

    // Oczekiwanie na odpowiedź od kasy
    while (msgrcv(kolejka_kasy, &msg, sizeof(KomunikatKasa) - sizeof(long), getpid(), 0) == -1) {
        if (errno != EINTR) {
            perror("Blad odbierania komunikatu z kolejki kasy");
            semafor_v(SEM_WOLNE_MIEJSCA_N);
            ipc_odlacz();
            return EXIT_FAILURE;
        }
    }

    if (!msg.czy_zaakceptowano) {
        semafor_v(SEM_WOLNE_MIEJSCA_N); // Zwrot miejsca — nikt nie wszedł
        log_zdarzenie("Odejscie od kasy bez biletu (wiek: %d, powod: %d).",
                      msg.wiek, msg.powod_odrzucenia);
        ipc_odlacz();
        return EXIT_SUCCESS;
    }

    // Wejście (miejsce na semaforze SEM_WOLNE_MIEJSCA_N jest już zajęte)
    semafor_p(SEM_MUTEX_SHM);
    shm->osoby_w_srodku++;
    int liczba_osob = shm->osoby_w_srodku;
    semafor_v(SEM_MUTEX_SHM);

    log_zdarzenie("Wejście do muzeum (wiek: %d, EOG: %s). Liczba osób w srodku: %d/%d.", 
                   wiek, czy_eog ? "TAK" : "NIE", liczba_osob, shm->pojemnosc_max_N);
    semafor_p(SEM_MUTEX_SHM);
    int obecny_czas = shm->minuta_dnia;
    int czas_zamkniecia = pobierz_czas_zamkniecia(shm);
    semafor_v(SEM_MUTEX_SHM);

    int min_czas = 1000000 / SKALA_MINUTY_US; // minimalny czas zwiedzania w minutach (1 sekunda w skali symulacji)
    if (min_czas < 1) min_czas = 1;
    int max_czas = czas_zamkniecia - obecny_czas;
    int czas_zwiedzania;

    if (max_czas <= min_czas) {
        czas_zwiedzania = (max_czas > 0) ? max_czas : 1; // jeśli muzeum zamyka się wcześniej niż minimalny czas zwiedzania, ustawiamy minimalny czas
    } else {
        czas_zwiedzania = (rand() % (max_czas - min_czas + 1)) + min_czas; // losowy czas zwiedzania w minutach
    }
    for (int i = 0; i < czas_zwiedzania; i++) {
        struct timespec ts;
        ts.tv_sec = SKALA_MINUTY_US / 1000000;
        ts.tv_nsec = (SKALA_MINUTY_US % 1000000) * 1000;
        nanosleep(&ts, NULL);

        // Jeśli zbliża się zamknięcie lub ogłoszono ewakuację, wychodzimy od razu
        if (!shm->symulacja_aktywna ||
            shm->status == MUZEUM_ZAMYKANIE_SAL ||
            shm->status == MUZEUM_ZAMKNIETE ||
            shm->status == MUZEUM_EWAKUACJA) {
            break;
        }
    }

    // wyjście z muzeum
    semafor_p(SEM_MUTEX_SHM);
    shm->osoby_w_srodku--;
    liczba_osob = shm->osoby_w_srodku;
    semafor_v(SEM_MUTEX_SHM);

    semafor_v(SEM_WOLNE_MIEJSCA_N);

    log_zdarzenie("Opuszczanie muzeum. Liczba osob w srodku: %d/%d.",
                  liczba_osob, shm->pojemnosc_max_N);

    ipc_odlacz();
    return EXIT_SUCCESS;
}