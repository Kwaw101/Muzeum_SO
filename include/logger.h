#ifndef LOGGER_H
#define LOGGER_H

#include "ipc_utils.h"

void logger_init(const IPCContext *ctx, const char *rola);

void log_event(const char *format, ...);

void log_raport_kasy(const char *format, ...);

#endif