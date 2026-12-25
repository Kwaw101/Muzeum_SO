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

static void spij(int minuty) {
    long long czas_us = (long long)minuty * SKALA_MINUTY_US;
    struct timespec ts;
    ts.tv_sec  = czas_us / 1000000;
    ts.tv_nsec = (czas_us % 1000000) * 1000L;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {}
}

int main(void) {
    if (ipc_podlacz() == -1) {
        return EXIT_FAILURE;
    }
    logger_ustaw_role("ZWIEDZAJACY");
    StanMuzeumSHM *shm = ipc_pobierz_shm();
    int kolejka_kasy = ipc_pobierz_kolejke_kasy();
    int kolejka_kontroli = ipc_pobierz_kolejke_kontroli();
    pid_t moj_pid = getpid();

    // unikalne ziarno dla każdego zwiedzającego
    srand((unsigned int)(time(NULL) ^ getpid()));
    int wiek = WIEK_WYMAGANY_OPIEKUN + (rand() % (WIEK_MAX - WIEK_WYMAGANY_OPIEKUN + 1));
    Plec plec = (rand() % 2 == 0) ? PLEC_KOBIETA : PLEC_MEZCZYZNA;
    bool z_dzieckiem = (wiek >= WIEK_DARMOWY_OGOLNY) && ((rand() % 100) < 20);
    int liczba_osob = z_dzieckiem ? 2 : 1;
    bool czy_eog = (rand() % 2) == 0; // losowo EOG lub poza EOG
    bool rezerwacja_online = (rand() % 100) < PROCENT_REZERWACJI_ONLINE; // losowo rezerwacja online

    if (wiek < WIEK_DARMOWY_OGOLNY || (czy_eog && wiek < WIEK_DARMOWY_EOG)) {
        // jeśli osoba ma wejście darmowe, losowanie czy ma rezerwację online
        rezerwacja_online = (rand() % 100) < 85; // 15% szans na brak rezerwacji online
    }

    // losowanie czy zwiedzajacy ma bagaż i jego wymiarów
    int bagaz_dl = 0, bagaz_sz = 0, bagaz_wys = 0;
    bool bagaz = (rand() % 100) < PROCENT_Z_BAGAZEM;

    if (bagaz) {
        bagaz_dl  = 20 + (rand() % (BAGAZ_MAX_DLUGOSC_CM - 19));   // 20..55
        bagaz_sz  = 15 + (rand() % (BAGAZ_MAX_SZEROKOSC_CM - 14)); // 15..35
        bagaz_wys = 10 + (rand() % (BAGAZ_MAX_WYSOKOSC_CM - 9));   // 10..20

        if ((rand() % 100) < PROCENT_BAGAZ_ZA_DUZY) {
            // Gwarancja przekroczenia losowego wymiaru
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
    int poj_max = shm->pojemnosc_max_N;
    semafor_v(SEM_MUTEX_SHM);

    if (!otwarte) {
        log_zdarzenie("Muzeum zamkniete, zwiedzajacy odchodzi (wiek: %d, EOG: %s).",
                      wiek, czy_eog ? "TAK" : "NIE");
        ipc_odlacz();
        return EXIT_SUCCESS;
    }

    // sprawdzanie czy rodzic wejdzie z dzieckiem
    if (liczba_osob > poj_max) {
        log_zdarzenie("Pojemnosc muzeum (%d) za mala dla rodzica z dzieckiem (%d osoby).",
                      poj_max, liczba_osob);
        ipc_odlacz();
        return EXIT_SUCCESS;
    }

    // Zajęcie 1 lub 2 miejsc z puli N przed kasą
    if (semafor_p_ile(SEM_WOLNE_MIEJSCA_N, liczba_osob) == -1) {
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
    msg.pid_opiekuna = z_dzieckiem ? moj_pid : 0; // dodanie możliwości wejścia z dziekciem
    msg.liczba_osob = liczba_osob;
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
        log_zdarzenie("Odejście od kasy bez biletu (wiek: %d, liczba osób: %d, powód: %d).",
                      msg.wiek, liczba_osob, msg.powod_odrzucenia);
        ipc_odlacz();
        return EXIT_SUCCESS;
    }

    int kwota_zaplacona = msg.kwota_pln;

    // kontrola na jednej z dwóch bramkach 
    KomunikatKontrola req = {0};
    req.mtype = MSG_KONTROLA_REQ;
    req.pid_zwiedzajacego = moj_pid;
    req.nr_bramki = -1;
    req.liczba_osob = liczba_osob;
    req.plec = plec;
    req.bagaz_dlugosc_cm = bagaz_dl;
    req.bagaz_szerokosc_cm = bagaz_sz;
    req.bagaz_wysokosc_cm = bagaz_wys;

    if (msgsnd(kolejka_kontroli, &req, sizeof(KomunikatKontrola) - sizeof(long), 0) == -1) {
        perror("Blad wysylania komunikatu do kolejki kontroli");
        semafor_v_ile(SEM_WOLNE_MIEJSCA_N, liczba_osob);
        ipc_odlacz();
        return EXIT_FAILURE;
    }

    while (msgrcv(kolejka_kontroli, &req, sizeof(KomunikatKontrola) - sizeof(long), moj_pid, 0) == -1) {
        if (errno != EINTR) {
            perror("Blad odbierania komunikatu z kolejki kontroli");
            semafor_v_ile(SEM_WOLNE_MIEJSCA_N, liczba_osob);
            ipc_odlacz();
            return EXIT_FAILURE;
        }
    }

    if (req.nr_bramki < 0) {
        log_zdarzenie("Odesłany spod bramek (muzeum się zamyka, zwalniam: %d).", liczba_osob);
        semafor_v_ile(SEM_WOLNE_MIEJSCA_N, liczba_osob);
        ipc_odlacz();
        return EXIT_SUCCESS;
    }

    // Czas spędzony na stanowisku kontroli (1-2 minuty)
    spij(1 + (rand() % 2));

    semafor_p(SEM_MUTEX_SHM);
    bool otwarte_po_kontroli = shm->symulacja_aktywna && (shm->status == MUZEUM_OTWARTE);
    semafor_v(SEM_MUTEX_SHM);

    bool czy_przechodzi = req.czy_zaakceptowano && otwarte_po_kontroli;

    KomunikatKontrola zwolnij = {0};
    zwolnij.mtype = MSG_KONTROLA_ZWOLNIJ;
    zwolnij.pid_zwiedzajacego = moj_pid;
    zwolnij.nr_bramki = req.nr_bramki;
    zwolnij.liczba_osob = liczba_osob;
    zwolnij.czy_wszedl = czy_przechodzi;
    zwolnij.powod_odrzucenia = req.czy_zaakceptowano ? (otwarte_po_kontroli ? ODRZUCENIE_BRAK : ODRZUCENIE_MUZEUM_ZAMKNIETE) : req.powod_odrzucenia;

    while (msgsnd(kolejka_kontroli, &zwolnij, sizeof(KomunikatKontrola) - sizeof(long), 0) == -1) {
        if (errno != EINTR) {
            perror("Blad wysylania zwolnienia bramki");
            break;
        }
    }

    // odrzucenie za bagaż, zwrot w kasie jeśli builet był płatny 
    if (!req.czy_zaakceptowano) {
        log_zdarzenie("Odrzucenie na bramce %d (bagaz %dx%dx%d > %dx%dx%d cm, osob: %d).",
                      req.nr_bramki, bagaz_dl, bagaz_sz, bagaz_wys,
                      BAGAZ_MAX_DLUGOSC_CM, BAGAZ_MAX_SZEROKOSC_CM, BAGAZ_MAX_WYSOKOSC_CM,
                      liczba_osob);

        if (kwota_zaplacona > 0) {
            KomunikatKasa zwrot = {0};
            zwrot.mtype = MSG_KASA_ZWROT_REQ;
            zwrot.pid_zwiedzajacego = moj_pid;
            zwrot.liczba_osob = liczba_osob;
            zwrot.kwota_pln = kwota_zaplacona;
            zwrot.powod_odrzucenia = ODRZUCENIE_ZA_DUZY_BAGAZ;

            if (msgsnd(kolejka_kasy, &zwrot, sizeof(KomunikatKasa) - sizeof(long), 0) != -1) {
                while (msgrcv(kolejka_kasy, &zwrot, sizeof(KomunikatKasa) - sizeof(long), moj_pid, 0) == -1) {
                    if (errno != EINTR) {
                        break;
                    }
                }
                if (zwrot.czy_zaakceptowano) {
                    log_zdarzenie("Odebrano zwrot %d PLN w kasie za duzy bagaz (osob: %d).",
                                  kwota_zaplacona, liczba_osob);
                }
            }
        } else {
            log_zdarzenie("Bilet darmowy (0 PLN) - brak zwrotu gotowki za duzy bagaz.");
        }

        semafor_v_ile(SEM_WOLNE_MIEJSCA_N, liczba_osob);
        ipc_odlacz();
        return EXIT_SUCCESS;
    }

    if (!otwarte_po_kontroli) {
        log_zdarzenie("Muzeum zamknelo sie podczas kontroli na bramce %d.", req.nr_bramki);
        semafor_v_ile(SEM_WOLNE_MIEJSCA_N, liczba_osob);
        ipc_odlacz();
        return EXIT_SUCCESS;
    }

    // Wejście (miejsce na semaforze SEM_WOLNE_MIEJSCA_N jest już zajęte)
    semafor_p(SEM_MUTEX_SHM);
    shm->osoby_w_srodku += liczba_osob;
    int liczba_w_srodku = shm->osoby_w_srodku;
    int pojemnosc_max = shm->pojemnosc_max_N;
    int obecny_czas = shm->minuta_dnia;
    int czas_zamkniecia = pobierz_czas_zamkniecia(shm);
    semafor_v(SEM_MUTEX_SHM);

    log_zdarzenie("Wejscie do muzeum z bramki %d (%s, plec: %s, wiek: %d, EOG: %s, bagaz: %dx%dx%d). W srodku: %d/%d.",
                  req.nr_bramki,
                  z_dzieckiem ? "rodzic+dziecko" : "sam",
                  (plec == PLEC_KOBIETA) ? "K" : "M",
                  wiek, czy_eog ? "TAK" : "NIE",
                  bagaz_dl, bagaz_sz, bagaz_wys,
                  liczba_w_srodku, pojemnosc_max);

    int min_czas = 1000000 / SKALA_MINUTY_US; // minimalny czas zwiedzania w minutach (1 sekunda w skali symulacji)
    if (min_czas < 1) {
        min_czas = 1;
    }
    int max_czas = czas_zamkniecia - obecny_czas;
    int czas_zwiedzania;

    if (max_czas <= min_czas) {
        czas_zwiedzania = (max_czas > 0) ? max_czas : 1;
    } else {
        czas_zwiedzania = (rand() % (max_czas - min_czas + 1)) + min_czas;
    }

    for (int i = 0; i < czas_zwiedzania; i++) {
        spij(1);
        if (!shm->symulacja_aktywna ||
            shm->status == MUZEUM_ZAMYKANIE_SAL ||
            shm->status == MUZEUM_ZAMKNIETE ||
            shm->status == MUZEUM_EWAKUACJA) {
            break;
        }
    }

    // wyjście z muzeum
    semafor_p(SEM_MUTEX_SHM);
    shm->osoby_w_srodku -= liczba_osob;
    shm->kontrola_wyszli += liczba_osob;
    liczba_w_srodku = shm->osoby_w_srodku;
    pojemnosc_max = shm->pojemnosc_max_N;
    semafor_v(SEM_MUTEX_SHM);

    log_zdarzenie("Opuszczanie muzeum. Liczba osob w srodku: %d/%d.",
                  liczba_osob, shm->pojemnosc_max_N);
    
    semafor_v_ile(SEM_WOLNE_MIEJSCA_N, liczba_osob);
    
    ipc_odlacz();
    return EXIT_SUCCESS;
}