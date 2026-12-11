# Host stress tests (x86/ARM PC): name scan, money scan, logger threads, settings fuzz.
# Runs the real mod sources against a fake memory map with AddressSanitizer + UBSan.
CXX ?= g++
SRCS := harness.cpp ../mod/src/program/namescan.cpp ../mod/src/program/moneyscan.cpp ../mod/src/logger/Logger.cpp
FLAGS := -std=gnu++20 -O1 -g -Istub -I../mod/src/program -lpthread

test: harness
	ASAN_OPTIONS=detect_leaks=0 ./harness

tsan: harness_tsan
	./harness_tsan

harness: $(SRCS)
	$(CXX) $(SRCS) $(FLAGS) -fsanitize=address,undefined -fno-sanitize-recover=undefined -o $@

harness_tsan: $(SRCS)
	$(CXX) $(SRCS) $(FLAGS) -fsanitize=thread -o $@

.PHONY: test tsan
