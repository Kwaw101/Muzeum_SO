#ifndef IPC_UTILS_H
#define IPC_UTILS_H

#include "ipc_types.h"

int ipc_utworz(int pojemnosc_N);   // Wywołanie dyrektora na starcie
int ipc_podlacz(void);         // Wywołanie kasjera, technicznego, zwiedzajacego, generator
void ipc_odlacz(void);         // Odłączenie pamięci dzielonej przed zakończeniem procesu
void ipc_usun(void);      // koncowe wywolanie dyrektora, usuwa kolejki i pamięć dzieloną

StanMuzeumSHM* ipc_pobierz_shm(void);
int ipc_pobierz_kolejke_kasy(void);
int ipc_pobierz_kolejke_kontroli(void);
int ipc_pobierz_kolejke_dyrektora(void);

int semafor_p(SemIndex nr_semafora); // zmniejszanie semafora
int semafor_v(SemIndex nr_semafora); // zwiększanie semafora

int semafor_p_ile(SemIndex nr_semafora, int ile); // zmniejszanie semafora gdy wchodzi więcej niż 1 osoba (np. rodzic + dziecko)
int semafor_v_ile(SemIndex nr_semafora, int ile); // zwiekszanie semafora gdy wychodzi więcej niż 1 osoba (np. rodzic + dziecko)

#endif