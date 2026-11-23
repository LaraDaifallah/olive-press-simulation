# Safiya's focused modules and tests; shared stage logic is unchanged.
CC = gcc
CFLAGS = -g -Wall -Wextra -Isrc
LDLIBS = -lm
OMPFLAGS = -fopenmp

CORE = src/stages.c src/utils.c
BIN = test_stages test_faults test_performance test_summary test_fault_policy test_remainder test_managed_shutdown demo_fault_handling

all: $(BIN)

test_stages: tests/test_stages.c $(CORE) src/common.h src/stages.h src/utils.h
	$(CC) $(CFLAGS) -o $@ tests/test_stages.c $(CORE) $(LDLIBS)

test_faults: tests/test_faults.c src/faults.c src/faults.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/test_faults.c src/faults.c $(LDLIBS)

test_performance: tests/test_performance.c src/performance.c src/performance.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/test_performance.c src/performance.c $(LDLIBS)

test_summary: tests/test_summary.c src/production_summary.c src/production_summary.h
	$(CC) $(CFLAGS) $(OMPFLAGS) -o $@ tests/test_summary.c src/production_summary.c $(LDLIBS)

test_fault_policy: tests/test_fault_policy.c src/fault_policy.c src/fault_policy.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/test_fault_policy.c src/fault_policy.c $(LDLIBS)

test_remainder: tests/test_remainder.c $(CORE) src/common.h src/stages.h src/utils.h
	$(CC) $(CFLAGS) -o $@ tests/test_remainder.c $(CORE) $(LDLIBS)

test_managed_shutdown: tests/test_managed_shutdown.c src/managed_shutdown.c src/managed_shutdown.h
	$(CC) $(CFLAGS) -o $@ tests/test_managed_shutdown.c src/managed_shutdown.c $(LDLIBS)

demo_fault_handling: tests/demo_fault_handling.c src/fault_policy.c src/managed_shutdown.c src/fault_policy.h src/managed_shutdown.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/demo_fault_handling.c src/fault_policy.c src/managed_shutdown.c $(LDLIBS)

benchmark_summary: tests/benchmark_summary.c src/production_summary.c src/production_summary.h
	$(CC) $(CFLAGS) -O2 $(OMPFLAGS) -o $@ tests/benchmark_summary.c src/production_summary.c $(LDLIBS)

test: $(BIN)
	./test_remainder
	./test_performance
	./test_faults
	./test_fault_policy
	./demo_fault_handling
	./test_managed_shutdown
	OMP_NUM_THREADS=2 ./test_summary
	./test_stages

# Keep familiar commands as aliases for the single focused suite.
test_handling test_extended: test

# Recursive calls keep clean/build ordered even with parallel make.
debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="$(CFLAGS) -D_DEBUG_" all

clean:
	$(RM) src/*.o tests/*.o $(BIN) benchmark_summary

.PHONY: all test test_handling test_extended debug clean
