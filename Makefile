# Thin wrapper around CMake. All real build logic lives in CMakeLists.txt.

BUILD_DIR  ?= build
BUILD_TYPE ?= Debug
JOBS       ?= $(shell sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)
CMAKE_ARGS ?=

CMAKE_CACHE := $(BUILD_DIR)/CMakeCache.txt

.PHONY: all build configure test run debug release rebuild clean

all: build

$(CMAKE_CACHE):
	cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=$(BUILD_TYPE) $(CMAKE_ARGS)

configure:
	cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=$(BUILD_TYPE) $(CMAKE_ARGS)

build: $(CMAKE_CACHE)
	cmake --build $(BUILD_DIR) -j $(JOBS)

test: build
	ctest --test-dir $(BUILD_DIR) --output-on-failure -j $(JOBS)

run: build
	./$(BUILD_DIR)/bin/f77interpret $(ARGS)

debug:
	$(MAKE) configure build BUILD_TYPE=Debug

release:
	$(MAKE) configure build BUILD_TYPE=Release

rebuild: clean all

clean:
	rm -rf $(BUILD_DIR)
