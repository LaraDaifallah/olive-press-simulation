# Olive Press Simulation - ENCS4330 Project #1
CC      = gcc
CFLAGS  = -g -Wall -Wextra -Isrc
LDLIBS  =

SRC_COMMON = src/stages.c src/utils.c
OBJ_COMMON = $(SRC_COMMON:.c=.o)

BIN = test_stages supervisor

# fake programs to test the supervisor alone
STUB_NAMES = reception cleaning washing crushing malaxation pressing qc gui
STUBS      = $(addprefix stubs/,$(STUB_NAMES))

all: $(BIN)

test_stages: tests/test_stages.o $(OBJ_COMMON)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

supervisor: src/supervisor.o src/utils.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

%.o: %.c src/common.h
	$(CC) $(CFLAGS) -c $< -o $@

# the same stub built with every program name
stubs: $(STUBS)
$(STUBS): tests/stub_stage.o src/utils.o
	@mkdir -p stubs
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# run the supervisor with the stubs
run-stubs: supervisor stubs
	./supervisor configs/default.txt stubs

# debug build for the doctor gdb method
debug: CFLAGS += -D_DEBUG_
debug: clean all

clean:
	$(RM) src/*.o tests/*.o $(BIN)
	$(RM) -r stubs

.PHONY: all clean debug stubs run-stubs
