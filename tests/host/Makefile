# Host-side tests for .wux parsing, decryption and the extraction pipeline.
# They build the same sources with the host compiler under AddressSanitizer
# and UndefinedBehaviorSanitizer, which the console toolchain lacks.
#   make -C tests/host        build and run
CXX      ?= g++
CC       ?= gcc
SRC      := ../../src
CXXFLAGS := -std=c++17 -O1 -g -Wall -Wextra -Wshadow -Wformat=2 \
            -Wformat-nonliteral -fsanitize=address,undefined \
            -fno-sanitize-recover=all -fno-omit-frame-pointer -I$(SRC) -MMD -MP
MODULES  := aes_cbc wux_container wud_toc fst tmd ticket key_file
OBJS     := $(addprefix build/,$(addsuffix .o,$(MODULES))) build/tiny_aes.o
CFLAGS   := -std=c11 -O1 -g -Wall -Wextra -Wshadow -Wformat=2 \
            -fsanitize=address,undefined -fno-sanitize-recover=all -MMD -MP
TESTS    := $(patsubst %.cpp,build/%.o,$(filter-out test_guitext.cpp test_pipeline.cpp,$(wildcard test_*.cpp)))
# The extraction pipeline builds against the stand-ins in pipeline_stubs/
# (searched before src/) for the console logger and filesystem headers.
PIPEINC  := -Ipipeline_stubs -I$(SRC)
PIPEFLAGS := $(filter-out -I$(SRC),$(CXXFLAGS)) $(PIPEINC)
PIPEOBJS := $(addprefix build/pipe/,$(addsuffix .o,wux_installer \
            test_pipeline pipeline_main fs_utils logger_stub pipeline_wraps))
COMMONOBJS := build/check.o build/alloc_fail.o build/wux_image.o

# GuiText and GuiElement build against the stand-ins in gui_stubs/ (searched
# before src/) and glm from the console toolchain's portlibs (header-only).
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif
GUIFLAGS := $(filter-out -I$(SRC),$(CXXFLAGS)) -Wno-unused-parameter -Igui_stubs \
            -I$(SRC) -idirafter $(DEVKITPRO)/portlibs/ppc/include
GUIOBJS  := build/GuiText.o build/GuiElement.o build/test_guitext.o

.PHONY: run clean
run: build/host_tests build/pipeline_tests
	./build/host_tests
	./build/pipeline_tests

build/host_tests: $(OBJS) $(TESTS) $(GUIOBJS) $(COMMONOBJS)
	$(CXX) $(CXXFLAGS) $^ -o $@

# Wrap statvfs so the pipeline tests can set the free space.
build/pipeline_tests: $(OBJS) $(PIPEOBJS) $(COMMONOBJS)
	$(CXX) $(CXXFLAGS) $^ -Wl,--wrap=statvfs -o $@

build/%.o: $(SRC)/wux/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/tiny_aes.o: $(SRC)/wux/tiny_aes.c | build
	$(CC) $(CFLAGS) -c $< -o $@

build/%.o: %.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/pipe/wux_installer.o: $(SRC)/wux/wux_installer.cpp | build/pipe
	$(CXX) $(PIPEFLAGS) -c $< -o $@

build/pipe/%.o: %.cpp | build/pipe
	$(CXX) $(PIPEFLAGS) -c $< -o $@

build/pipe/fs_utils.o: $(SRC)/fs/fs_utils.c | build/pipe
	$(CC) $(CFLAGS) $(PIPEINC) -c $< -o $@

build/pipe/logger_stub.o: pipeline_stubs/logger_stub.c | build/pipe
	$(CC) $(CFLAGS) $(PIPEINC) -c $< -o $@

build/Gui%.o: $(SRC)/gui/Gui%.cpp | build
	$(CXX) $(GUIFLAGS) -c $< -o $@

build/test_guitext.o: test_guitext.cpp check.h | build
	$(CXX) $(GUIFLAGS) -c $< -o $@

build build/pipe:
	mkdir -p $@

clean:
	rm -rf build

-include $(wildcard build/*.d build/pipe/*.d)
