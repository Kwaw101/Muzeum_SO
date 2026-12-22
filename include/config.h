#ifndef CONFIG_H
#define CONFIG_H

#include <signal.h>

#define IPC_FTOK_PATH               "Makefile"
#define IPC_PROJ_SHM                'M'
#define IPC_PROJ_SEM                'S'
#define IPC_PROJ_MSG_KASA           'K'
#define IPC_PROJ_MSG_KONTROLA       'C'
#define IPC_PROJ_MSG_DYREKTOR       'D'

#define LOG_SYMULACJA_PATH          "logs/symulacja.log"
#define LOG_RAPORT_KASY_PATH        "logs/raport_kasy.txt"

#define BIN_KASJER_PATH             "./bin/kasjer"
#define BIN_TECHNICZNY_PATH         "./bin/techniczny"
#define BIN_ZWIEDZAJACY_PATH        "./bin/zwiedzajacy"
#define BIN_GENERATOR_PATH          "./bin/generator"

#define DOMYSLNA_POJEMNOSC_N        50
#define LICZBA_KAS_K                2
#define LICZBA_BRAMEK_KONTROLI      2
#define MAX_OSOB_NA_BRAMCE          3
#define MAX_PRZEPUSZCZEN_W_KOLEJCE  5

#define CENA_BILETU_EOG_PLN         22
#define CENA_BILETU_POZA_EOG_PLN    32

#define WIEK_MIN                    1
#define WIEK_MAX                    100
#define WIEK_WYMAGANY_OPIEKUN       10
#define WIEK_DARMOWY_OGOLNY         18
#define WIEK_DARMOWY_EOG            26

#define PROCENT_REZERWACJI_ONLINE   1

#define GODZINA_OTWARCIA_MIN        (9 * 60)
#define GODZINA_ZAMKNIECIA_ZWYKLA   (18 * 60)
#define GODZINA_ZAMKNIECIA_NOKTURN  (21 * 60)

#define DARMOWY_PIATEK_START_MIN    (18 * 60)
#define DARMOWY_PIATEK_KONIEC_MIN   (21 * 60 + 45)

#define MINUTY_OPUSZCZANIA_SAL      30

#define SKALA_MINUTY_US             100000

#define BAGAZ_MAX_DLUGOSC_CM        55
#define BAGAZ_MAX_SZEROKOSC_CM      35
#define BAGAZ_MAX_WYSOKOSC_CM       20
#define PROCENT_Z_BAGAZEM           20
#define PROCENT_BAGAZ_ZA_DUZY       25

#define SYGNAL_WSTRZYMAJ_WEJSCIA    SIGUSR1
#define SYGNAL_WZNOW_WEJSCIA        SIGUSR2
#define SYGNAL_EWAKUACJA            (SIGRTMIN + 1)

#endif