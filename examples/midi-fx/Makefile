# SPDX-License-Identifier: MIT
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
# Octaver (octaver.cpp), Pulse (pulse.cpp) and Drum Euclid (drum_euclid.cpp), three MIDI FX: each one library with both
# entry points.
#   make            each as .clap and .so with CXX (the MPC Sample's aarch64 Linux compiler for the MPC)
# CLAP's headers (github.com/free-audio/clap, MIT) from CLAP_INCLUDE.
CLAP_INCLUDE ?= ../../third_party/clap/include
FLAGS := -std=c++17 -O2 -fPIC -shared -fvisibility=hidden -Wall -Wextra -I../../include -I$(CLAP_INCLUDE)
COMMON := notes.cpp screen.cpp formats.cpp

all: octaver.clap octaver.so pulse.clap pulse.so drum_euclid.clap drum_euclid.so

%.so: %.cpp $(COMMON) midi_fx.h ../../include/sample_screen.h
	$(CXX) $(FLAGS) $< $(COMMON) -o $@

%.clap: %.so
	cp $< $@

clean:
	rm -f octaver.clap octaver.so pulse.clap pulse.so drum_euclid.clap drum_euclid.so

.PHONY: all clean
