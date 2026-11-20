# Olive Press Simulation - ENCS4330 Project #1
CC      = gcc
CFLAGS  = -g -Wall -Wextra -Isrc
LDLIBS  = -lm
OMPFLAGS = -fopenmp

SRC_COMMON = src/stages.c src/utils.c
OBJ_COMMON = $(SRC_COMMON:.c=.o)

BIN = test_stages test_performance test_faults test_summary test_edges

all: $(BIN)

test_stages: tests/test_stages.o $(OBJ_COMMON)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

test_performance: tests/test_performance.o src/performance.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

src/performance.o tests/test_performance.o: src/performance.h

test_faults: tests/test_faults.o src/faults.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

src/faults.o tests/test_faults.o: src/faults.h

test_summary: tests/test_summary.c src/production_summary.c src/production_summary.h
	$(CC) $(CFLAGS) $(OMPFLAGS) -o $@ tests/test_summary.c src/production_summary.c $(LDLIBS)

benchmark_summary: tests/benchmark_summary.c src/production_summary.c src/production_summary.h
	$(CC) $(CFLAGS) -O2 $(OMPFLAGS) -o $@ tests/benchmark_summary.c src/production_summary.c $(LDLIBS)

test_edges: tests/test_edges.c src/performance.c src/faults.c src/production_summary.c src/common.h src/performance.h src/faults.h src/production_summary.h
	$(CC) $(CFLAGS) $(OMPFLAGS) -o $@ tests/test_edges.c src/performance.c src/faults.c src/production_summary.c $(LDLIBS)

# Optional fixtures: no changes to teammates' production implementations.
test_olive_edges: tests/test_olive_edges.c $(SRC_COMMON) src/faults.c src/common.h src/stages.h src/faults.h
	$(CC) $(CFLAGS) -o $@ tests/test_olive_edges.c $(SRC_COMMON) src/faults.c $(LDLIBS)

test_ipc_edges: tests/test_ipc_edges.c src/common.h
	$(CC) $(CFLAGS) -o $@ tests/test_ipc_edges.c $(LDLIBS)

test_validation: tests/test_validation.c src/input_validation.c src/input_validation.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/test_validation.c src/input_validation.c $(LDLIBS)

test_fault_policy: tests/test_fault_policy.c src/fault_policy.c src/fault_policy.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/test_fault_policy.c src/fault_policy.c $(LDLIBS)

test_managed_shutdown: tests/test_managed_shutdown.c src/managed_shutdown.c src/managed_shutdown.h
	$(CC) $(CFLAGS) -o $@ tests/test_managed_shutdown.c src/managed_shutdown.c $(LDLIBS)

demo_fault_handling: tests/demo_fault_handling.c src/fault_policy.c src/managed_shutdown.c src/fault_policy.h src/managed_shutdown.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/demo_fault_handling.c src/fault_policy.c src/managed_shutdown.c $(LDLIBS)

test_handling: test_fault_policy test_managed_shutdown demo_fault_handling
	./test_fault_policy
	./test_managed_shutdown
	./demo_fault_handling

test_extended: test test_olive_edges test_ipc_edges test_validation
	./test_olive_edges
	./test_ipc_edges
	./test_validation

test: $(BIN)
	./test_stages
	./test_performance
	./test_faults
	./test_summary
	OMP_NUM_THREADS=1 ./test_edges
	OMP_NUM_THREADS=2 ./test_edges
	OMP_NUM_THREADS=4 ./test_edges

%.o: %.c src/common.h
	$(CC) $(CFLAGS) -c $< -o $@

# Debug build for the instructor's gdb method (children sleep 60s)
debug: CFLAGS += -D_DEBUG_
debug: clean all

clean:
	$(RM) src/*.o tests/*.o $(BIN) benchmark_summary test_olive_edges test_ipc_edges test_validation test_fault_policy test_managed_shutdown demo_fault_handling

.PHONY: all clean debug test test_extended test_handling
