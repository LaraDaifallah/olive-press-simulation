# Olive Press Simulation - ENCS4330 Project #1
CC      = gcc
CFLAGS  = -g -Wall -Wextra -Isrc
LDLIBS  =

SRC_COMMON = src/stages.c src/utils.c
OBJ_COMMON = $(SRC_COMMON:.c=.o)

BIN = test_stages supervisor

all: $(BIN)

test_stages: tests/test_stages.o $(OBJ_COMMON)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

%.o: %.c src/common.h
	$(CC) $(CFLAGS) -c $< -o $@

supervisor: src/supervisor.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# Debug build for the instructor's gdb method (children sleep 60s)
debug: CFLAGS += -D_DEBUG_
debug: clean all

clean:
	$(RM) src/*.o tests/*.o $(BIN)

.PHONY: all clean debug
