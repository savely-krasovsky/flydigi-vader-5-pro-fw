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
