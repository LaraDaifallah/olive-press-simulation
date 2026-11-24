# Olive Press Simulation - ENCS4330 Project #1
CC      = gcc
CFLAGS  = -g -Wall -Wextra -Isrc
LDLIBS  =

SRC_COMMON = src/stages.c src/utils.c
OBJ_COMMON = $(SRC_COMMON:.c=.o)

BIN = test_stages

# stage processes
STAGE_BINS = reception cleaning washing crushing malaxation pressing
STAGE_LIB = src/stage_runner.o src/config.o src/stages.o src/utils.o

all: $(BIN) $(STAGE_BINS)

reception: src/reception.o $(STAGE_LIB)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

cleaning washing crushing malaxation pressing: %: src/%.o $(STAGE_LIB)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

src/stage_runner.o src/reception.o: src/stage_runner.h src/config.h
src/config.o: src/config.h

test_stages: tests/test_stages.o $(OBJ_COMMON)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

%.o: %.c src/common.h src/utils.h
	$(CC) $(CFLAGS) -c $< -o $@

# Debug build for the instructor's gdb method (children sleep 60s)
debug: CFLAGS += -D_DEBUG_
debug: clean all

clean:
	$(RM) src/*.o tests/*.o $(BIN) $(STAGE_BINS)

.PHONY: all clean debug
