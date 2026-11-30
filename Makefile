# SyncSafe - build with:  make        (release)
#                         make debug  (no optimisation, for gdb)
#                         make tsan   (ThreadSanitizer build)
#                         make test   (run every scenario many times)
CC      ?= gcc
BUILD   ?= build
OPT     ?= -O2
SAN     ?=
CFLAGS  := -std=gnu11 -Wall -Wextra -pedantic $(OPT) -g -pthread $(SAN)
LDFLAGS := -pthread $(SAN) -lm

SRC := $(wildcard src/*.c)
OBJ := $(patsubst src/%.c,$(BUILD)/%.o,$(SRC))
HDR := $(wildcard src/*.h)
BIN := $(BUILD)/syncsafe

.PHONY: all debug tsan run test test-tsan helgrind clean

all: $(BIN)

$(BIN): $(OBJ)
	$(CC) $(OBJ) -o $@ $(LDFLAGS)

$(BUILD)/%.o: src/%.c $(HDR) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD):
	mkdir -p $(BUILD)

debug:
	$(MAKE) BUILD=build-debug OPT=-O0 all

tsan:
	$(MAKE) BUILD=build-tsan OPT=-O1 SAN=-fsanitize=thread all

run: all
	./$(BIN)

test: all
	bash scripts/run_tests.sh --runs 20

test-tsan: tsan
	bash scripts/run_tests.sh --runs 5 --tsan

# Valgrind/Helgrind needs an unoptimised build and SMALL numbers (it is ~100x slower)
SCEN ?= prodcons
HG_ARGS ?= --threads 3 --iterations 200
helgrind: debug
	valgrind --tool=helgrind --error-exitcode=1 ./build-debug/syncsafe --scenario $(SCEN) $(HG_ARGS) --no-color

clean:
	rm -rf build build-debug build-tsan test_logs
