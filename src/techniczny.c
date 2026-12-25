#include "config.h"
#include "ipc_types.h"
#include "ipc_utils.h"
#include "logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <unistd.h>
#include <time.h>
#include <string.h>
#include <errno.h>
#include <sys/msg.h>

typedef struct {
    KomunikatKontrola req;
    int przepuszczono;
    bool zalogowano_limit;
} Oczekujacy;

static volatile sig_atomic_t dzialaj = 1;
static Oczekujacy *kolejka = NULL;
static size_t liczba_oczekujacych = 0;
static size_t pojemnosc_kolejki = 0;

static void obsluga_zakonczenia(int sig) {
    (void)sig;
    dzialaj = 0;
}

static const char *nazwa_plci(Plec p) {
    if (p == PLEC_KOBIETA)   return "K";
    if (p == PLEC_MEZCZYZNA) return "M";
    return "-";
}

static bool czy_bagaz(const KomunikatKontrola *req) {
    return (req->bagaz_dlugosc_cm   <= BAGAZ_MAX_DLUGOSC_CM) &&
           (req->bagaz_szerokosc_cm <= BAGAZ_MAX_SZEROKOSC_CM) &&
           (req->bagaz_wysokosc_cm  <= BAGAZ_MAX_WYSOKOSC_CM);
}

static void formatuj_bagaz(const KomunikatKontrola *req, char *buf, size_t size) {
    if (req->bagaz_dlugosc_cm == 0 &&
        req->bagaz_szerokosc_cm == 0 &&
        req->bagaz_wysokosc_cm == 0) {
        snprintf(buf, size, "brak");
    } else {
        snprintf(buf, size, "%dx%dx%d",
                 req->bagaz_dlugosc_cm,
                 req->bagaz_szerokosc_cm,
                 req->bagaz_wysokosc_cm);
    }
}

static void wyslij_odpowiedz(int kolejka_kontroli, KomunikatKontrola *msg) {
    msg->mtype = msg->pid_zwiedzajacego;
    while (msgsnd(kolejka_kontroli, msg, sizeof(KomunikatKontrola) - sizeof(long), 0) == -1) {
        if (errno == EINTR) {
            continue;
        }
        perror("Blad msgsnd w technicznym");
        return;
    }
}

static int dodaj_do_kolejki(const KomunikatKontrola *req) {
    if (liczba_oczekujacych == pojemnosc_kolejki) {
        size_t nowa_poj = (pojemnosc_kolejki == 0) ? 64 : pojemnosc_kolejki * 2;
        Oczekujacy *nowa = realloc(kolejka, nowa_poj * sizeof(Oczekujacy));
        if (!nowa) {
            perror("Blad realloc kolejki kontroli");
            return -1;
        }
        kolejka = nowa;
        pojemnosc_kolejki = nowa_poj;
    }
    kolejka[liczba_oczekujacych].req = *req;
    kolejka[liczba_oczekujacych].przepuszczono = 0;
    kolejka[liczba_oczekujacych].zalogowano_limit = false;
    liczba_oczekujacych++;
    return 0;
}

static void usun_z_kolejki(size_t idx) {
    if (idx + 1 < liczba_oczekujacych) {
        memmove(&kolejka[idx], &kolejka[idx + 1],
                (liczba_oczekujacych - idx - 1) * sizeof(Oczekujacy));
    }
    liczba_oczekujacych--;
}

// w pierwszej kolejności wybór bramki tej samej płci, w kolejnej pusta bramka
static int wybierz_bramke(const StanMuzeumSHM *shm, Plec plec, int liczba_osob) {
    int pusta_bramka = -1;
    for (int b = 0; b < LICZBA_BRAMEK_KONTROLI; b++) {
        const StanBramki *br = &shm->bramki[b];
        if (br->liczba_osob + liczba_osob > MAX_OSOB_NA_BRAMCE) {
            continue;
        }
        if (br->plec == plec) {
            return b;
        }
        if (br->plec == PLEC_BRAK && pusta_bramka == -1) {
            pusta_bramka = b;
        }
    }
    return pusta_bramka;
}

static void odrzuc_wszystkich(StanMuzeumSHM *shm, int kolejka_kontroli) {
        while (liczba_oczekujacych > 0) {
            KomunikatKontrola req = kolejka[0].req;
            usun_z_kolejki(0);

            semafor_p(SEM_MUTEX_SHM);
            if(shm->oczekujacy_przed_kontrola > 0) {
                shm->oczekujacy_przed_kontrola--;
            }
            req.aktualnie_w_srodku = shm->osoby_w_srodku;
            req.minuta_zdarzenia = shm->minuta_dnia;
            semafor_v(SEM_MUTEX_SHM);

            req.nr_bramki = -1;
            req.czy_zaakceptowano = false;
            req.czy_wszedl = false;
            req.powod_odrzucenia = ODRZUCENIE_MUZEUM_ZAMKNIETE;
            wyslij_odpowiedz(kolejka_kontroli, &req);
        }
}

static void przygotuj_wejscie(StanMuzeumSHM *shm, size_t idx, int b, KomunikatKontrola *odp, int *stan_bramki_out) {
    KomunikatKontrola req = kolejka[idx].req;
    usun_z_kolejki(idx);
    if (shm->oczekujacy_przed_kontrola > 0) {
        shm->oczekujacy_przed_kontrola--;
    }

    StanBramki *br = &shm->bramki[b];
    if (br->plec == PLEC_BRAK) {
        br->plec = req.plec;
    }
    br->liczba_osob += req.liczba_osob;
    br->liczba_doroslych += 1;

    int zapisano = 0;
    for (int s = 0; s < MAX_OSOB_NA_BRAMCE && zapisano < req.liczba_osob; s++) {
        if (br->pidy_na_bramce[s] == 0) {
            br->pidy_na_bramce[s] = req.pid_zwiedzajacego;
            zapisano++;
        }
    }

    // Gwarantowane nieblokujące zajęcie semafora bramki (miejsca już sprawdzone)
    SemIndex sem_br = (b == 0) ? SEM_BRAMKA_0 : SEM_BRAMKA_1;
    semafor_p_ile(sem_br, req.liczba_osob);

    bool ok = czy_bagaz(&req);
    req.nr_bramki = b;
    req.czy_zaakceptowano = ok;
    req.czy_wszedl = ok;
    req.powod_odrzucenia = ok ? ODRZUCENIE_BRAK : ODRZUCENIE_ZA_DUZY_BAGAZ;
    req.aktualnie_w_srodku = shm->osoby_w_srodku;
    req.minuta_zdarzenia = shm->minuta_dnia;

    *odp = req;
    *stan_bramki_out = br->liczba_osob;
}

static void przydziel_bramki(StanMuzeumSHM *shm, int kolejka_kontroli) {
    while (liczba_oczekujacych > 0) {
        semafor_p(SEM_MUTEX_SHM);
        bool otwarte = shm->symulacja_aktywna && (shm->status == MUZEUM_OTWARTE);
        if (!otwarte) {
            semafor_v(SEM_MUTEX_SHM);
            odrzuc_wszystkich(shm, kolejka_kontroli);
            return;
        }

        // 1. Próba wpuszczenia pierwszej osoby (grupy) w kolejce
        int bramka_0 = wybierz_bramke(shm, kolejka[0].req.plec, kolejka[0].req.liczba_osob);
        if (bramka_0 != -1) {
            KomunikatKontrola odp = {0};
            int na_bramce = 0;
            int przep = kolejka[0].przepuszczono;
            przygotuj_wejscie(shm, 0, bramka_0, &odp, &na_bramce);
            semafor_v(SEM_MUTEX_SHM);

            char bagaz_txt[48];
            formatuj_bagaz(&odp, bagaz_txt, sizeof(bagaz_txt));

            if (przep > 0) {
                log_zdarzenie("Bramka %d [%d/%d] <- PID %d | %s, %d os. | bagaz: %s | %s (pominiety: %dx)",
                              bramka_0, na_bramce, MAX_OSOB_NA_BRAMCE,
                              (int)odp.pid_zwiedzajacego, nazwa_plci(odp.plec),
                              odp.liczba_osob, bagaz_txt,
                              odp.czy_zaakceptowano ? "OK" : "ZA DUZY BAGAZ",
                              przep);
            } else {
                log_zdarzenie("Bramka %d [%d/%d] <- PID %d | %s, %d os. | bagaz: %s | %s",
                              bramka_0, na_bramce, MAX_OSOB_NA_BRAMCE,
                              (int)odp.pid_zwiedzajacego, nazwa_plci(odp.plec),
                              odp.liczba_osob, bagaz_txt,
                              odp.czy_zaakceptowano ? "OK" : "ZA DUZY BAGAZ");
            }
            
            wyslij_odpowiedz(kolejka_kontroli, &odp);
            continue;
        }

        // 2. Limit 5 przepuszczeń dla jednej osoby
        if (kolejka[0].przepuszczono >= MAX_PRZEPUSZCZEN_W_KOLEJCE) {
            bool zaloguj = !kolejka[0].zalogowano_limit;
            kolejka[0].zalogowano_limit = true;
            pid_t pid_czek = kolejka[0].req.pid_zwiedzajacego;
            Plec plec_czek = kolejka[0].req.plec;
            int ile_osob = kolejka[0].req.liczba_osob;
            semafor_v(SEM_MUTEX_SHM);

            if (zaloguj) {
                log_zdarzenie("Limit przepuszczen (%d) dla PID %d (%s, %d os.) - oprozniam bramki.",
                              MAX_PRZEPUSZCZEN_W_KOLEJCE, (int)pid_czek, nazwa_plci(plec_czek), ile_osob);
            }
            return;
        }

        // 3. Szukamy pierwszej pasującej osoby za czołem kolejki
        size_t wybrany = 0;
        int wybrana_bramka = -1;
        for (size_t i = 1; i < liczba_oczekujacych; i++) {
            int b = wybierz_bramke(shm, kolejka[i].req.plec, kolejka[i].req.liczba_osob);
            if (b != -1) {
                wybrany = i;
                wybrana_bramka = b;
                break;
            }
        }

        if (wybrana_bramka == -1) {
            semafor_v(SEM_MUTEX_SHM);
            return;
        }

        for (size_t j = 0; j < wybrany; j++) {
            kolejka[j].przepuszczono++;
        }

        KomunikatKontrola odp = {0};
        int na_bramce = 0;
        int licznik_czola = kolejka[0].przepuszczono;
        przygotuj_wejscie(shm, wybrany, wybrana_bramka, &odp, &na_bramce);
        semafor_v(SEM_MUTEX_SHM);

        char bagaz_txt[48];
        formatuj_bagaz(&odp, bagaz_txt, sizeof(bagaz_txt));

        log_zdarzenie("Bramka %d [%d/%d] <- PID %d | %s, %d os. | bagaz: %s | %s | PRZEP. %d/%d",
                      wybrana_bramka, na_bramce, MAX_OSOB_NA_BRAMCE,
                      (int)odp.pid_zwiedzajacego, nazwa_plci(odp.plec),
                      odp.liczba_osob, bagaz_txt,
                      odp.czy_zaakceptowano ? "OK" : "ZA DUZY BAGAZ",
                      licznik_czola, MAX_PRZEPUSZCZEN_W_KOLEJCE);
        
        wyslij_odpowiedz(kolejka_kontroli, &odp);
    }
}

static void zwolnij_bramke(StanMuzeumSHM *shm, const KomunikatKontrola *msg, int kolejka_kontroli) {
    int b = msg->nr_bramki;
    if (b < 0 || b >= LICZBA_BRAMEK_KONTROLI) {
        return;
    }

    semafor_p(SEM_MUTEX_SHM);
    StanBramki *br = &shm->bramki[b];

    int usunieto = 0;
    for (int s = 0; s < MAX_OSOB_NA_BRAMCE && usunieto < msg->liczba_osob; s++) {
        if (br->pidy_na_bramce[s] == msg->pid_zwiedzajacego) {
            br->pidy_na_bramce[s] = 0;
            usunieto++;
        }
    }

    br->liczba_osob -= msg->liczba_osob;
    if (br->liczba_osob < 0) {
        br->liczba_osob = 0;
    }
    br->liczba_doroslych -= 1;
    if (br->liczba_doroslych < 0) {
        br->liczba_doroslych = 0;
    }
    if (br->liczba_osob == 0) {
        br->plec = PLEC_BRAK;
        br->liczba_doroslych = 0;
    }

    if (msg->czy_wszedl) {
        shm->kontrola_wpuszczeni += msg->liczba_osob;
    } else if (msg->powod_odrzucenia == ODRZUCENIE_ZA_DUZY_BAGAZ) {
        shm->odrzuceni_za_bagaz += msg->liczba_osob;
    }

    SemIndex sem_br = (b == 0) ? SEM_BRAMKA_0 : SEM_BRAMKA_1;
    semafor_v_ile(sem_br, msg->liczba_osob);

    int stan_po = br->liczba_osob;
    Plec plec_po = br->plec;
    semafor_v(SEM_MUTEX_SHM);

    log_zdarzenie("Bramka %d [%d/%d, %s] -> PID %d (%d os.)",
                  b, stan_po, MAX_OSOB_NA_BRAMCE, nazwa_plci(plec_po),
                  (int)msg->pid_zwiedzajacego, msg->liczba_osob);

    przydziel_bramki(shm, kolejka_kontroli);
}

int main(void) {
    struct sigaction sa = {0};
    sa.sa_handler = obsluga_zakonczenia;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    if (ipc_podlacz() == -1) {
        fprintf(stderr, "Nie mozna podlaczyc technicznego do IPC.\n");
        return EXIT_FAILURE;
    }

    logger_ustaw_role("TECHNICZNY");
    StanMuzeumSHM *shm = ipc_pobierz_shm();
    int kolejka_kontroli = ipc_pobierz_kolejke_kontroli();

    log_zdarzenie("Kontrola otwarta: %d bramki x %d os., bagaz <= %dx%dx%d cm, limit przep.: %d.",
                  LICZBA_BRAMEK_KONTROLI, MAX_OSOB_NA_BRAMCE,
                  BAGAZ_MAX_DLUGOSC_CM, BAGAZ_MAX_SZEROKOSC_CM, BAGAZ_MAX_WYSOKOSC_CM,
                  MAX_PRZEPUSZCZEN_W_KOLEJCE);

    KomunikatKontrola msg;
    while (dzialaj) {
        // Priorytet dla MSG_KONTROLA_ZWOLNIJ przed MSG_KONTROLA_REQ
        ssize_t odebrano = msgrcv(kolejka_kontroli, &msg, sizeof(KomunikatKontrola) - sizeof(long),
                                  -MSG_KONTROLA_REQ, 0);
        if (odebrano == -1) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        if (msg.mtype == MSG_KONTROLA_ZWOLNIJ) {
            zwolnij_bramke(shm, &msg, kolejka_kontroli);
        } else if (msg.mtype == MSG_KONTROLA_REQ) {
            if (dodaj_do_kolejki(&msg) == -1) {
                msg.nr_bramki = -1;
                msg.czy_zaakceptowano = false;
                msg.czy_wszedl = false;
                msg.powod_odrzucenia = ODRZUCENIE_MUZEUM_ZAMKNIETE;
                wyslij_odpowiedz(kolejka_kontroli, &msg);
                continue;
            }
            semafor_p(SEM_MUTEX_SHM);
            shm->oczekujacy_przed_kontrola++;
            semafor_v(SEM_MUTEX_SHM);

            przydziel_bramki(shm, kolejka_kontroli);
        }
    }

    // Bezpieczne rozładowanie osób czekających na odpowiedź przy wyłączaniu
    odrzuc_wszystkich(shm, kolejka_kontroli);
    while (msgrcv(kolejka_kontroli, &msg, sizeof(KomunikatKontrola) - sizeof(long),
                  MSG_KONTROLA_REQ, IPC_NOWAIT) != -1) {
        msg.nr_bramki = -1;
        msg.czy_zaakceptowano = false;
        msg.czy_wszedl = false;
        msg.powod_odrzucenia = ODRZUCENIE_MUZEUM_ZAMKNIETE;
        wyslij_odpowiedz(kolejka_kontroli, &msg);
    }

    semafor_p(SEM_MUTEX_SHM);
    int wpuszczeni = shm->kontrola_wpuszczeni;
    int wyszli = shm->kontrola_wyszli;
    int odrz_bagaz = shm->odrzuceni_za_bagaz;
    semafor_v(SEM_MUTEX_SHM);

    log_zdarzenie("Koniec pracy kontroli (wpuszczeni: %d, wyszli: %d, odrzuceni za bagaz: %d).", wpuszczeni, wyszli, odrz_bagaz);

    free(kolejka);
    ipc_odlacz();
    return EXIT_SUCCESS;
}