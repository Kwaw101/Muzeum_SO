CC       := gcc
CFLAGS   := -Wall -Wextra -std=c11 -D_POSIX_C_SOURCE=200809L -D_XOPEN_SOURCE=700 -pthread -Iinclude
LDFLAGS  := -pthread

SRC_DIR  := src
INC_DIR  := include
OBJ_DIR  := obj
BIN_DIR  := bin
LOG_DIR  := logs

COMMON_SRCS := $(SRC_DIR)/ipc_utils.c $(SRC_DIR)/logger.c
COMMON_OBJS := $(OBJ_DIR)/ipc_utils.o $(OBJ_DIR)/logger.o
HEADERS     := $(INC_DIR)/config.h $(INC_DIR)/ipc_types.h $(INC_DIR)/ipc_utils.h $(INC_DIR)/logger.h

TARGETS := $(BIN_DIR)/dyrektor \
           $(BIN_DIR)/kasjer \
           $(BIN_DIR)/techniczny \
           $(BIN_DIR)/zwiedzajacy \
           $(BIN_DIR)/generator

.PHONY: all dirs clean clean_ipc clean_logs distclean run

all: dirs $(TARGETS)

dirs:
	@mkdir -p $(OBJ_DIR) $(BIN_DIR) $(LOG_DIR)

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c $(HEADERS)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/dyrektor: $(OBJ_DIR)/dyrektor.o $(COMMON_OBJS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

$(BIN_DIR)/kasjer: $(OBJ_DIR)/kasjer.o $(COMMON_OBJS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

$(BIN_DIR)/techniczny: $(OBJ_DIR)/techniczny.o $(COMMON_OBJS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

$(BIN_DIR)/zwiedzajacy: $(OBJ_DIR)/zwiedzajacy.o $(COMMON_OBJS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

$(BIN_DIR)/generator: $(OBJ_DIR)/generator.o $(COMMON_OBJS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

run: all
	./$(BIN_DIR)/dyrektor

clean:
	rm -rf $(OBJ_DIR) $(BIN_DIR)

clean_ipc:
	@echo "Czyszczenie zasobów IPC (pamięć dzielona, semafory, kolejki komunikatów)..."
	-ipcrm -a 2>/dev/null || true

clean_logs:
	rm -f $(LOG_DIR)/*.log $(LOG_DIR)/*.txt
