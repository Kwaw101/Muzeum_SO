#ifndef LOGGER_H
#define LOGGER_H

void logger_ustaw_role(const char *nazwa_roli); //ustawienie nazwy procesu

void log_zdarzenie(const char *format, ...); // zapisanie komunikatu do symualcja.log i na ekran

void log_raport_kasy(const char *format, ...); // podsumowanie finansowe do raport_kasy.txt

#endif