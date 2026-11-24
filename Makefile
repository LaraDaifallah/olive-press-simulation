# Asoura - Olive Press Simulation
# ENCS4330 Project #1

CC      = gcc
CFLAGS  = -g -Wall -Wextra -Isrc
LDLIBS  =

# Shared simulation implementation
SRC_COMMON = src/stages.c src/utils.c
OBJ_COMMON = $(SRC_COMMON:.c=.o)

# Main programs
BIN = test_stages supervisor

# Actual stage processes
STAGE_BINS = reception cleaning washing crushing malaxation pressing
STAGE_LIB = src/stage_runner.o src/config.o src/stages.o src/utils.o

# Isolated supervisor testing programs
STUB_NAMES = reception cleaning washing crushing malaxation pressing qc gui
STUBS = $(addprefix stubs/,$(STUB_NAMES))

# Default build uses actual stage implementations
all: $(BIN) $(STAGE_BINS)

# Reception process
reception: src/reception.o $(STAGE_LIB)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# Remaining stage processes
cleaning washing crushing malaxation pressing: %: src/%.o $(STAGE_LIB)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# Supervisor process using the actual configuration parser
supervisor: src/supervisor.o src/utils.o src/config.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# Stage testing program
test_stages: tests/test_stages.o $(OBJ_COMMON)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# Header dependencies
src/stage_runner.o src/reception.o: src/stage_runner.h src/config.h
src/config.o: src/config.h
src/supervisor.o: src/config.h

# General compilation rule
%.o: %.c src/common.h src/utils.h
	$(CC) $(CFLAGS) -c $< -o $@

# Optional isolated supervisor tests
stubs: $(STUBS)

$(STUBS): tests/stub_stage.o src/utils.o
	@mkdir -p stubs
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

run-stubs: supervisor stubs
	./supervisor configs/default.txt stubs

# Debug build
debug: CFLAGS += -D_DEBUG_
debug: clean all

# Remove generated build files
clean:
	$(RM) src/*.o tests/*.o $(BIN) $(STAGE_BINS)
	$(RM) -r stubs

.PHONY: all clean debug stubs run-stubs