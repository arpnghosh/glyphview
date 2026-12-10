CXX ?= g++
CXXFLAGS := -std=c++20 -O2 -Wall -Wextra $(shell pkg-config --cflags sdl3 2>/dev/null)
LDFLAGS := $(shell pkg-config --libs sdl3 2>/dev/null || echo -lSDL3)

SRC := source/main.cpp
TARGET := source/ttf_viewer

.PHONY: all run clean test

all: $(TARGET)

$(TARGET): $(SRC)
	$(CXX) $(CXXFLAGS) $(SRC) $(LDFLAGS) -o $@

run: $(TARGET)
	./$(TARGET)

test:
	$(MAKE) -C tests test

clean:
	rm -f $(TARGET) tests/test_main
