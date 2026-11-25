# Asoura - Intelligent Olive Press Simulation
# ENCS4330 Project #1

CC       = gcc
CFLAGS   = -g -Wall -Wextra -Isrc
LDLIBS   = -lm
OMPFLAGS = -fopenmp
GUILIBS  = -lglut -lGLU -lGL -lpng

# Shared simulation implementation
SRC_COMMON = src/stages.c src/utils.c
OBJ_COMMON = $(SRC_COMMON:.c=.o)

# Actual stage processes
STAGE_BINS = reception cleaning washing crushing malaxation pressing

STAGE_LIB = src/stage_runner.o src/config.o src/stages.o \
            src/utils.o src/faults.o src/telemetry.o

# Independent tests and demonstrations
TEST_BINS = test_stages test_faults test_performance test_summary \
            test_fault_policy test_remainder test_managed_shutdown \
            demo_fault_handling

# Main programs
BIN = supervisor qc gui $(TEST_BINS)

# Isolated supervisor testing programs
STUB_NAMES = reception cleaning washing crushing malaxation pressing qc gui
STUBS = $(addprefix stubs/,$(STUB_NAMES))

# Default build
all: $(BIN) $(STAGE_BINS)

# Reception process
reception: src/reception.o $(STAGE_LIB)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# Remaining stage processes
cleaning washing crushing malaxation pressing: %: src/%.o $(STAGE_LIB)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# Supervisor process with system telemetry
supervisor: src/supervisor.o src/utils.o src/config.o src/telemetry.o \
            src/fault_policy.o src/managed_shutdown.o src/performance.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# Quality Control process with official alarm telemetry
qc: src/qc.o src/config.o src/utils.o src/faults.o \
    src/performance.o src/telemetry.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# OpenGL dashboard
gui: src/gui.o src/config.o src/utils.o
	$(CC) $(CFLAGS) -o $@ $^ $(GUILIBS) $(LDLIBS)

# Stage simulation test
test_stages: tests/test_stages.o $(OBJ_COMMON)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# Fault injection test
test_faults: tests/test_faults.c src/faults.c src/faults.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/test_faults.c src/faults.c $(LDLIBS)

# Performance metrics test
test_performance: tests/test_performance.c src/performance.c src/performance.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/test_performance.c src/performance.c $(LDLIBS)

# OpenMP production summary test
test_summary: tests/test_summary.c src/production_summary.c src/production_summary.h
	$(CC) $(CFLAGS) $(OMPFLAGS) -o $@ tests/test_summary.c src/production_summary.c $(LDLIBS)

# Fault policy test
test_fault_policy: tests/test_fault_policy.c src/fault_policy.c src/fault_policy.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/test_fault_policy.c src/fault_policy.c $(LDLIBS)

# Remaining olive quantity test
test_remainder: tests/test_remainder.c $(SRC_COMMON) src/common.h src/stages.h src/utils.h
	$(CC) $(CFLAGS) -o $@ tests/test_remainder.c $(SRC_COMMON) $(LDLIBS)

# Managed shutdown test
test_managed_shutdown: tests/test_managed_shutdown.c src/managed_shutdown.c src/managed_shutdown.h
	$(CC) $(CFLAGS) -o $@ tests/test_managed_shutdown.c src/managed_shutdown.c $(LDLIBS)

# Fault handling demonstration
demo_fault_handling: tests/demo_fault_handling.c src/fault_policy.c src/managed_shutdown.c src/fault_policy.h src/managed_shutdown.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/demo_fault_handling.c src/fault_policy.c src/managed_shutdown.c $(LDLIBS)

# Serial versus OpenMP benchmark
benchmark_summary: tests/benchmark_summary.c src/production_summary.c src/production_summary.h
	$(CC) $(CFLAGS) -O2 $(OMPFLAGS) -o $@ tests/benchmark_summary.c src/production_summary.c $(LDLIBS)

# Header dependencies
src/stage_runner.o src/reception.o: src/stage_runner.h src/stages.h src/config.h src/faults.h src/telemetry.h

src/faults.o: src/faults.h
src/config.o: src/config.h
src/supervisor.o: src/config.h src/telemetry.h src/fault_policy.h src/managed_shutdown.h src/performance.h
src/fault_policy.o: src/fault_policy.h
src/managed_shutdown.o: src/managed_shutdown.h
src/telemetry.o: src/telemetry.h
src/performance.o: src/performance.h

src/qc.o: src/config.h src/faults.h src/performance.h src/telemetry.h

src/gui.o: src/config.h src/telemetry.h
src/stages.o tests/test_stages.o: src/stages.h

$(addprefix src/,$(addsuffix .o,$(STAGE_BINS))): src/stage_runner.h src/stages.h

# General compilation rule
%.o: %.c src/common.h src/utils.h
	$(CC) $(CFLAGS) -c $< -o $@

# Independent test suite
test: $(TEST_BINS)
	./test_remainder
	./test_performance
	./test_faults
	./test_fault_policy
	./demo_fault_handling
	./test_managed_shutdown
	OMP_NUM_THREADS=2 ./test_summary
	./test_stages

# Test aliases
test_handling test_extended: test

# Run the actual simulation
run: all
	./supervisor configs/default.txt .

# No graphical display required. Real production/QC; only GUI is a test fixture.
test_dashboard: tests/test_dashboard.c src/telemetry.h src/common.h
	$(CC) $(CFLAGS) -o $@ tests/test_dashboard.c $(LDLIBS)

regression: supervisor qc $(STAGE_BINS) test_dashboard
	python3 tests/test_final_integration.py

# Optional isolated supervisor tests
stubs: $(STUBS)

$(STUBS): tests/stub_stage.o src/utils.o
	@mkdir -p stubs
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

run-stubs: supervisor stubs
	./supervisor configs/default.txt stubs

# Debug build
debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="$(CFLAGS) -D_DEBUG_" all

# Remove generated build files
clean:
	$(RM) src/*.o tests/*.o $(BIN) $(STAGE_BINS) benchmark_summary test_dashboard
	$(RM) -r stubs

.PHONY: all test test_handling test_extended run stubs run-stubs debug clean regression
