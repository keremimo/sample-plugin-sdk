# SPDX-License-Identifier: MIT
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
# Builds the host library, the tools, the examples and the tests for this computer (Linux or macOS):
#   make          everything in build/
#   make test     and runs the tests
# For the MPC Sample (aarch64 Linux), build with its cross compiler: make CXX=aarch64-linux-gnu-g++ (no tests then).
CXX ?= c++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Werror
INCLUDES := -Iinclude -Ihost/include -Ithird_party/clap/include
BUILD := build
SHARED := -shared -fPIC -fvisibility=hidden
LIBS := $(if $(filter Linux,$(shell uname)),-ldl -pthread,)

HOST_SOURCES := host/src/companion_host.cpp host/src/companion_session.cpp
HOST_OBJECTS := $(HOST_SOURCES:host/src/%.cpp=$(BUILD)/host/%.o)
HEADERS := $(wildcard include/*.h host/include/sample_host/*.h)

all: $(BUILD)/libsample_host.a $(BUILD)/sample-preview $(BUILD)/sample-companion-helper \
     $(BUILD)/screen-example.so $(BUILD)/screen-example.clap \
     $(BUILD)/octaver.so $(BUILD)/octaver.clap $(BUILD)/pulse.so $(BUILD)/pulse.clap \
     $(BUILD)/drum_euclid.so $(BUILD)/drum_euclid.clap \
     $(BUILD)/host_tests $(BUILD)/midi_fx_tests $(BUILD)/steps_tests $(BUILD)/companion-fixture.so $(BUILD)/plain-vst2.so

$(BUILD)/host/%.o: host/src/%.cpp $(HEADERS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -fPIC $(INCLUDES) -c $< -o $@

$(BUILD)/libsample_host.a: $(HOST_OBJECTS)
	rm -f $@
	ar rcs $@ $^

$(BUILD)/sample-preview: tools/preview/preview.cpp tools/preview/png.h $(BUILD)/libsample_host.a $(HEADERS)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $< $(BUILD)/libsample_host.a $(LIBS) -o $@

$(BUILD)/sample-companion-helper: tools/companion-helper/main.cpp $(BUILD)/libsample_host.a
	$(CXX) $(CXXFLAGS) $(INCLUDES) $< $(BUILD)/libsample_host.a $(LIBS) -o $@

$(BUILD)/screen-example.so: examples/screen-example/screen_example.cpp include/sample_screen.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(SHARED) $(INCLUDES) $< -o $@

$(BUILD)/screen-example.clap: $(BUILD)/screen-example.so
	cp $< $@

MIDI_FX := $(addprefix examples/midi-fx/,notes.cpp screen.cpp formats.cpp)
$(BUILD)/octaver.so $(BUILD)/pulse.so $(BUILD)/drum_euclid.so: $(BUILD)/%.so: examples/midi-fx/%.cpp $(MIDI_FX) examples/midi-fx/midi_fx.h include/sample_screen.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(SHARED) $(INCLUDES) $< $(MIDI_FX) -o $@

$(BUILD)/octaver.clap $(BUILD)/pulse.clap $(BUILD)/drum_euclid.clap: $(BUILD)/%.clap: $(BUILD)/%.so
	cp $< $@

$(BUILD)/midi_fx_tests: tests/midi_fx_tests.cpp
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $< $(LIBS) -o $@

$(BUILD)/steps_tests: tests/steps_tests.cpp examples/midi-fx/notes.cpp examples/midi-fx/midi_fx.h include/sample_screen.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $< examples/midi-fx/notes.cpp -o $@

$(BUILD)/host_tests: tests/host_tests.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $< -o $@

$(BUILD)/companion-fixture.so: tests/companion_fixture.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) $(SHARED) $(INCLUDES) $< -o $@

$(BUILD)/plain-vst2.so: tests/plain_vst2.cpp
	$(CXX) $(CXXFLAGS) $(SHARED) $< -o $@

test: all
	$(BUILD)/host_tests
	$(BUILD)/steps_tests
	$(BUILD)/midi_fx_tests $(BUILD)
	sh tests/run.sh $(BUILD)

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
