# Firmware of the Flydigi Vader 5 Pro: the main MCU in main/, the controller's
# radio and the USB receiver in telink/, the companion chip in si/. Each part
# has a Makefile of its own, which builds and tests it. This one runs them with
# the paths of the machine and has the same goals for every image. TARGET names
# one of them.
SHELL := sh
.DELETE_ON_ERROR:
.DEFAULT_GOAL := build

# local.mk is this machine's own settings and is not tracked. It can set any
# variable below, for example F5_TOOLS := ../vader-toolchain.
-include local.mk
include tools/toolchain.env

# tools/setup.sh and tools/setup.ps1 install the SDK and compilers here.
F5_TOOLS ?= work/toolchain
F5_SDK ?= $(F5_TOOLS)/sdk/$(F5_SDK_VERSION)
F5_BIN ?= $(F5_TOOLS)/tc32/bin
# The Windows compiler loads DLLs that sit next to it.
ifeq ($(OS)$(MAKELEVEL),Windows_NT0)
export PATH := $(abspath $(F5_BIN));$(PATH)
endif
HOSTCC ?= cc
# "make venv" installs the test packages and clang-format into work/venv, and
# the tests and "make format" then use it.
ifeq ($(OS),Windows_NT)
SYSTEM_PYTHON ?= python
VENV_PYTHON := work/venv/Scripts/python.exe
VENV_CLANG_FORMAT := work/venv/Scripts/clang-format.exe
else
SYSTEM_PYTHON ?= python3
VENV_PYTHON := work/venv/bin/python
VENV_CLANG_FORMAT := work/venv/bin/clang-format
endif
PYTHON ?= $(or $(wildcard $(VENV_PYTHON)),$(SYSTEM_PYTHON))
CLANG_TIDY ?= clang-tidy
CLANG_FORMAT ?= $(VENV_CLANG_FORMAT)

OUT ?= out
ifeq ($(strip $(OUT)),)
$(error OUT is empty)
endif

TELINK := controller dongle
# JieLi's compiler runs on Linux only, so on Windows the companion is left out.
EVERY := main $(TELINK) $(if $(filter Windows_NT,$(OS)),,si)
TARGET ?=
ifneq ($(filter-out main $(TELINK) si,$(TARGET)),)
$(error Unknown TARGET. Choose main, controller, dongle or si)
endif
ifneq ($(filter-out $(EVERY),$(TARGET)),)
$(error TARGET=$(TARGET) needs Linux, WSL included)
endif
CHOSEN := $(or $(TARGET),$(EVERY))
# One file of tests is one image's. For diff, T names a suite of the main MCU,
# or with TARGET=si one of the SI's.
ifneq ($(and $(T),$(filter check,$(MAKECMDGOALS))),)
ifneq ($(words $(CHOSEN)),1)
$(error T names a file of tests of one image. Say which, as in "make check TARGET=dongle T=update")
endif
endif

# The Makefiles of the parts run in their own directories, so they get the
# paths in full. A bare name such as python3 stays as it is. The plus signs
# pass make's jobs on.
full_path = $(if $(findstring /,$(1)),$(abspath $(1)),$(1))
PART_MAKE = $(MAKE) -C $(1) F5_TOOLS="$(abspath $(F5_TOOLS))" PYTHON="$(call full_path,$(PYTHON))" \
            HOSTCC="$(HOSTCC)" CLANG_TIDY="$(CLANG_TIDY)"
MAIN_MAKE = $(call PART_MAKE,main) OUT="$(abspath $(OUT))/main"
TELINK_MAKE = $(call PART_MAKE,telink) OUT="$(abspath $(OUT))" F5_SDK="$(abspath $(F5_SDK))" \
              F5_BIN="$(abspath $(F5_BIN))"
SI_MAKE = $(call PART_MAKE,si) OUT="$(abspath $(OUT))/si" \
          $(if $(SDK_ROOT),SDK_ROOT="$(abspath $(SDK_ROOT))") \
          $(if $(ROM_SCRIPT),ROM_SCRIPT="$(abspath $(ROM_SCRIPT))") \
          $(if $(BT_LIB_DIR),BT_LIB_DIR="$(abspath $(BT_LIB_DIR))") \
          $(if $(REF_TOOLS),REF_TOOLS="$(abspath $(REF_TOOLS))") \
          $(if $(SDK_HEADERS_ONLY),SDK_HEADERS_ONLY="$(SDK_HEADERS_ONLY)") \
          $(if $(APP_CASE),APP_CASE="$(APP_CASE)") $(if $(APP),APP="$(APP)")

each = $(addprefix $(1)-,$(CHOSEN))
STEPS := build verify check lint
.PHONY: help doctor venv $(STEPS) $(foreach step,$(STEPS),$(addprefix $(step)-,main $(TELINK) si))
.PHONY: check-link diff diff-main diff-si lines mutations functions inspect compile-commands dist format format-check pinned-format clean

help:
	@echo "Setup"
	@echo "  make doctor            Check that the SDK, compilers and Python packages are in place"
	@echo "  make venv              Install the test packages and clang-format into work/venv"
	@echo "Build"
	@echo "  make -j4               Build the images into $(OUT): main, controller, dongle and si"
	@echo "  make -j4 dist          Build the released images and collect them in $(OUT)/dist"
	@echo "  make inspect TARGET=dongle  Write disassembly and symbols of a Telink image"
	@echo "  make clean             Remove the build products of all images"
	@echo "Test"
	@echo "  make verify            Check the headers, CRCs and memory layout of the images"
	@echo "  make -j4 check         Run every test, and the link between the two Telink images"
	@echo "  make check TARGET=main T=storage  Run one file of an image's tests; K=cache picks tests by name"
	@echo "  make -j16 diff         Compare the images of main and si with the factory ones"
	@echo "  make -j16 diff T=pass  Run one suite of Main's comparison, in parallel parts"
	@echo "  make -j16 diff TARGET=si T=arm_switch  Run one file of the SI's comparison"
	@echo "  make diff ACCEPT=DV-1  Record what differs under that entry of divergences.toml"
	@echo "  make -j8 lines D=apps/dongle/profile  List the lines of an SI directory that no scenario executes"
	@echo "  make -j8 mutations M=changes.txt T=flashplay_profiles  Try whether SI tests notice changes to the sources"
	@echo "  make functions OLD_ELF=before.elf  List the main MCU's functions that a change altered"
	@echo "Source"
	@echo "  make format            Rewrite the C sources with clang-format"
	@echo "  make format-check      Fail if clang-format would change a source"
	@echo "  make lint              Run the analyzers on the sources of the images"
	@echo "  make compile-commands  Write compile_commands.json of all images for clangd and CLion"
	@echo "Variables"
	@echo "  TARGET=main            One image for build, verify, check, lint and diff: main, controller, dongle or si"
	@echo "  OUT=out                Where the build products go"
	@echo "  SDK_ROOT=path          Use an external SI platform or an unpacked JieLi BR23 SDK"
	@echo "  SDK_HEADERS_ONLY=1     Use JieLi headers with the installed BR23 libraries"
	@echo "  ROM_SCRIPT=path        Select the SI board's mask ROM map independently of SDK_ROOT"
	@echo "  BT_LIB_DIR=path        Use btstack.a and btctrler.a from a separate SI build"
	@echo "  local.mk               Untracked settings of this machine, such as F5_TOOLS"

doctor:
	@CROSS="$(abspath $(F5_BIN))/tc32-elf-" F5_TOOLS="$(F5_TOOLS)" F5_SDK="$(F5_SDK)" F5_BIN="$(F5_BIN)" \
		HOSTCC="$(HOSTCC)" PYTHON="$(PYTHON)" CLANG_TIDY="$(CLANG_TIDY)" CLANG_FORMAT="$(CLANG_FORMAT)" \
		sh tools/doctor.sh

venv:
	$(SYSTEM_PYTHON) -m venv work/venv
	$(VENV_PYTHON) -m pip install -r tools/requirements.txt clang-format==$(F5_CLANG_FORMAT_VERSION)

build: $(call each,build)
verify: $(call each,verify)
# test_link.py runs the two Telink images against each other.
check: $(call each,check) $(if $(filter-out $(CHOSEN),$(TELINK)),,check-link)

# The goals of one image share its build products, so when several are asked for
# at once they take turns.
asked = $(foreach step,$(1),$(if $(filter $(step) $(step)-$(2),$(GOALS)),$(step)-$(2)))
GOALS := $(MAKECMDGOALS) $(if $(filter dist,$(MAKECMDGOALS)),build)
define take_turns
verify-$(1): | $(call asked,build,$(1))
check-$(1): | $(call asked,build verify,$(1))
$(if $(filter main si,$(1)),diff-$(1): | $(call asked,build verify check,$(1)))
endef
$(foreach image,$(CHOSEN),$(eval $(call take_turns,$(image))))

# These SI goals also stage and patch the Soundbox headers.
lint-si: | $(filter compile-commands,$(GOALS))
build-si verify-si check-si diff-si: | $(filter compile-commands,$(GOALS)) $(call asked,lint,si)

build-main:
	+$(MAIN_MAKE) all
verify-main:
	+$(MAIN_MAKE) verify
check-main:
	+$(MAIN_MAKE) verify check
lint-main:
	+$(MAIN_MAKE) lint

$(addprefix build-,$(TELINK)): build-%:
	+$(TELINK_MAKE) TARGET=$* all
$(addprefix verify-,$(TELINK)): verify-%:
	+$(TELINK_MAKE) TARGET=$* verify
$(addprefix check-,$(TELINK)): check-%:
	+$(TELINK_MAKE) TARGET=$* check
check-link: $(addprefix check-,$(TELINK))
	+$(TELINK_MAKE) link

build-si:
	+$(SI_MAKE) image
verify-si:
	+$(SI_MAKE) verify
check-si:
	+$(SI_MAKE) $(if $(T)$(K),,verify) check
lint-si:
	+$(SI_MAKE) lint

# Both Telink images write compile_commands.json to lint, so they take turns.
$(addprefix lint-,$(TELINK)): lint-%:
	+$(TELINK_MAKE) TARGET=$* lint
lint-controller: $(filter lint-dongle,$(call each,lint))
lint: $(call each,lint)

# The factory image to compare with is built once, from its tag, and kept. It
# depends on nothing, because the tag does not move.
REFERENCE := work/main-reconstruction-v1.elf
$(REFERENCE):
	F5_TOOLS="$(F5_TOOLS)" sh main/tools/reference.sh $@

# The Telink images have no factory build to compare with. T names a suite of
# Main unless TARGET says otherwise.
diff: $(addprefix diff-,$(filter main si,$(if $(T)$(ACCEPT),$(or $(TARGET),main),$(CHOSEN))))
diff-main: $(REFERENCE)
	+$(MAIN_MAKE) diff REF_ELF="$(abspath $(REFERENCE))"

# The SI builds its reference from a tag too.
diff-si:
	+$(SI_MAKE) diff

# What the tests of the SI execute of its sources and which changes to them
# they notice, see docs/testing.md. M is a path from this directory.
lines:
	+$(SI_MAKE) lines
mutations:
	+$(SI_MAKE) mutations $(if $(M),M="$(abspath $(M))")

functions:
	+$(MAIN_MAKE) functions

# The disassembly and symbols of a Telink image, the controller's when TARGET
# names none.
ONE_TELINK := $(or $(filter $(TELINK),$(TARGET)),controller)
inspect:
	+$(TELINK_MAKE) TARGET=$(ONE_TELINK) inspect

# All images. TARGET=dongle shows the sources that the two Telink
# images share as the receiver builds them.
compile-commands:
	+$(TELINK_MAKE) TARGET=$(ONE_TELINK) compile-commands
	+$(MAIN_MAKE) compile-commands
	$(if $(filter si,$(EVERY)),+$(SI_MAKE) compile-commands)

# The files of a GitHub release. The names carry no version, so that a link to
# the latest release keeps working. F5-SI.bin is the application alone, which
# the flasher packs into the factory container. Windows does not build it.
DIST := $(OUT)/dist
DIST_SI := $(filter si,$(EVERY))
dist: build-main $(addprefix build-,$(TELINK) $(DIST_SI))
	rm -rf "$(DIST)"
	mkdir -p "$(DIST)"
	cp "$(OUT)/main/main.bin" "$(DIST)/F5-Main.bin"
	cp "$(OUT)/controller/F5-RF-dev.bin" "$(DIST)/F5-RF.bin"
	cp "$(OUT)/dongle/F5-Dongle-dev.bin" "$(DIST)/F5-Dongle.bin"
	$(if $(DIST_SI),cp "$(OUT)/si/si.bin" "$(DIST)/F5-SI.bin")
	cp LICENSE NOTICE "$(DIST)"
	cd "$(DIST)" && sha256sum *.bin > SHA256SUMS

FORMATTED := $(wildcard telink/common/*.[ch] telink/controller/*.[ch] telink/dongle/*.[ch] \
                      telink/tools/*.c main/*/*.[ch] main/tests/*/*.[ch] \
                      si/sdk/*/*.[ch] si/sdk/cpu/br23/*.[ch] si/sdk/include_lib/*/*.[ch] \
                      si/apps/dongle/*.[ch] si/apps/dongle/*/*.[ch] si/apps/dongle/board/br23/*.[ch] \
                      si/tests/*/*.[ch] si/tests/link/minimal/*.[ch] \
                      si/tests/link/minimal/log_config/*.c)
# A venv from before the pin was added or moved must not format. A clang-format
# named with CLANG_FORMAT is taken as it is.
pinned-format:
ifeq ($(CLANG_FORMAT),$(VENV_CLANG_FORMAT))
	@"$(CLANG_FORMAT)" --version 2>/dev/null | grep -qwF "$(F5_CLANG_FORMAT_VERSION)" || \
		{ echo "No clang-format $(F5_CLANG_FORMAT_VERSION) in work/venv. Run make venv, or pass CLANG_FORMAT=" >&2; exit 1; }
endif

format: pinned-format
	$(CLANG_FORMAT) -i $(FORMATTED)

format-check: pinned-format
	$(CLANG_FORMAT) --dry-run --Werror $(FORMATTED)

clean:
	rm -rf "$(OUT)/controller" "$(OUT)/dongle" "$(OUT)/main" "$(OUT)/si" "$(DIST)"
