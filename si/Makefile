SHELL := sh
.DELETE_ON_ERROR:
F5_TOOLS ?= ../work/toolchain
PI32_CLANG ?= $(abspath $(F5_TOOLS)/jieli-linux-toolchains-20260730.1/pi32v2/bin/clang)
export PI32_CLANG
WORK := ../work/si
PYTHON ?= $(WORK)/venv/bin/python
REF ?= $(WORK)/app.bin

.PHONY: venv reference audit
venv:
	python3 -m venv $(WORK)/venv
	$(PYTHON) -m pip install -r tools/requirements.txt

reference:
	PYTHON="$(abspath $(PYTHON))" sh tools/reference.sh $(if $(UFW),"$(UFW)")

audit:
	$(PYTHON) research/audit.py "$(REF)"

.DEFAULT_GOAL := all
OUT ?= out
BIN := $(dir $(PI32_CLANG))
CFLAGS := -target pi32v2 -mcpu=r3 -Oz -std=c11 -ffreestanding -ffunction-sections -fdata-sections \
          -Wall -Wextra -Werror -I. -isystem $(BIN)../include
DIRS := base driver lighting link reconstruction storage system
SOURCES := $(sort $(wildcard $(addsuffix /*.c,$(DIRS))))
HEADERS := $(sort $(wildcard $(addsuffix /*.h,$(DIRS))))
OBJECTS := $(patsubst %.c,$(OUT)/%.o,$(SOURCES))
ELF := $(OUT)/component.elf
.PHONY: all
all: $(ELF)

$(ELF): $(OBJECTS) reconstruction/component.ld reconstruction/imports.ld
	$(BIN)ld --dont-complain-call-overflow -T reconstruction/component.ld \
	    -Map $(OUT)/component.map -o $@ $(OBJECTS)

$(OUT)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(PI32_CLANG) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d)

export PI32V2_EMU_BUILD := $(abspath $(WORK)/emu-build)
CLANG_FORMAT ?= ../work/venv/bin/clang-format

.PHONY: diff format format-check
format:
	$(CLANG_FORMAT) -i $(SOURCES) $(HEADERS)

format-check:
	$(CLANG_FORMAT) --dry-run -Werror $(SOURCES) $(HEADERS)

diff: $(ELF)
	$(PYTHON) tests/diff_link.py $(ELF) "$(REF)"

.PHONY: check check-main
check: $(ELF)
	$(PYTHON) tests/test_link.py $(ELF)

check-main: $(ELF)
	$(MAKE) -C ../main OUT=../out/main all ../out/main/layout.txt
	$(PYTHON) tests/test_main.py ../out/main/main.elf $(ELF)
