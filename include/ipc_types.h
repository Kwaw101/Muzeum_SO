#ifndef IPC_TYPES_H
#define IPC_TYPES_H

#include <stdbool.h>
#include <sys/types.h>
#include "config.h"

typedef enum {
    DZIEN_NIEDZIELA = 0,
    DZIEN_PONIEDZIALEK = 1,
    DZIEN_WTOREK = 2,       // Muzeum zamknięte
    DZIEN_SRODA = 3,        // Nokturn do 21:00
    DZIEN_CZWARTEK = 4,
    DZIEN_PIATEK = 5,       // Nokturn do 21:00 + darmowe 1. piątki 18:00-21:45
    DZIEN_SOBOTA = 6
} DzienTygodnia;

typedef enum {
    MUZEUM_ZAMKNIETE = 0,
    MUZEUM_OTWARTE = 1,
    MUZEUM_WSTRZYMANE = 2,
    MUZEUM_ZAMYKANIE_SAL = 3,
    MUZEUM_EWAKUACJA = 4
} StatusMuzeum;

typedef enum {
    PLEC_BRAK = 0,
    PLEC_KOBIETA = 1,
    PLEC_MEZCZYZNA = 2,
    PLEC_DZIECKO = 3
} Plec;

typedef enum {
    BILET_BRAK = 0,
    BILET_PLATNY_EOG = 1,
    BILET_PLATNY_POZA_EOG = 2,
    BILET_DARMOWY_REZERWACJA = 3,
    BILET_DARMOWY_PIERWSZY_PIATEK = 4
} TypBiletu;

typedef enum {
    ODRZUCENIE_BRAK = 0,
    ODRZUCENIE_MUZEUM_ZAMKNIETE = 1,
    ODRZUCENIE_BRAK_REZERWACJI_ONLINE = 2,
    ODRZUCENIE_BRAK_OPIEKUNA = 3,
    ODRZUCENIE_ZA_DUZY_BAGAZ = 4,
    ODRZUCENIE_PRZEDMIOT_NIEBEZPIECZNY = 5
} PowodOdrzucenia;

typedef struct {
    int id_bramki;
    int liczba_osob;
    int liczba_doroslych;
    Plec plec;
    pid_t pidy_na_bramce[MAX_OSOB_NA_BRAMCE];
} StanBramki;

typedef struct {
    int rok;
    int miesiac;
    int dzien_miesiaca; 
    DzienTygodnia dzien_tygodnia;
    int minuta_dnia;
    bool czy_pierwszy_piatek;

    StatusMuzeum status;
    bool symulacja_aktywna;
    pid_t pid_dyrektora;
    pid_t pid_kasjera;
    pid_t pid_technicznego;

    int pojemnosc_max_N;
    int osoby_w_srodku;
    int oczekujacy_przed_kontrola;

    StanBramki bramki[LICZBA_BRAMEK_KONTROLI];

    int sprzedane_bilety_eog;
    int sprzedane_bilety_poza_eog;
    int wydane_bilety_darmowe;
    int zwrocone_bilety_bagaz;
    int dostepne_bilety_z_zwrotow;
    long utarg_pln;

    int kontrola_wpuszczeni;
    int kontrola_wyszli;
    int odrzuceni_za_bagaz;
    int odrzuceni_za_przedmioty;
    int odrzuceni_w_kasie;
} StanMuzeumSHM;

typedef enum {
    SEM_MUTEX_SHM = 0,
    SEM_MUTEX_LOG = 1,
    SEM_WOLNE_MIEJSCA_N = 2,
    SEM_BRAMKA_0 = 3,
    SEM_BRAMKA_1 = 4,
    SEM_KOLEJKA_KONTROLI = 5,
    SEM_COUNT = 6
} SemIndex;

union semun {
    int val;
    struct semid_ds *buf;
    unsigned short *array;
    struct seminfo *__buf;
};

typedef enum {
    MSG_KASA_ZAKUP_REQ = 1,
    MSG_KASA_ZWROT_REQ = 2,
    MSG_KONTROLA_RAPORT = 3,
    MSG_DYREKTOR_EWAKUACJA_OK = 4,
    MSG_KONTROLA_ZWOLNIJ = 5,
    MSG_KONTROLA_REQ = 6
} TypKomunikatu;

typedef struct {
    long mtype; 
    pid_t pid_zwiedzajacego;
    pid_t pid_opiekuna;
    int liczba_osob;
    int wiek;
    bool czy_eog;
    bool ma_rezerwacje_online;

    bool czy_zaakceptowano;
    TypBiletu przyznany_bilet;
    PowodOdrzucenia powod_odrzucenia;
    int kwota_pln;
} KomunikatKasa;

typedef struct {
    long mtype;
    pid_t pid_zwiedzajacego;
    int nr_bramki;                 // -1 gdy brak przydziału (np. zamknięcie podczas czekania)
    int liczba_osob;               // 1 (sam) lub 2 (rodzic + dziecko < 10 lat)
    Plec plec;
    int bagaz_dlugosc_cm;
    int bagaz_szerokosc_cm;
    int bagaz_wysokosc_cm;
    bool czy_zaakceptowano;
    bool czy_wszedl;
    bool czy_wyszedl;
    PowodOdrzucenia powod_odrzucenia;
    int aktualnie_w_srodku;
    int minuta_zdarzenia;
} KomunikatKontrola;

#endif
