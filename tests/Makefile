CXXFLAGS := -std=c++17 -Wall -Wextra -g -fsanitize=address,undefined
ROOT := $(abspath ..)

.PHONY: test clean

test: test_main
	./test_main

test_main: test_main.cpp ../main.cpp
	$(CXX) $(CXXFLAGS) -DREPO_ROOT='"$(ROOT)"' -o $@ test_main.cpp

clean:
	rm -f test_main
