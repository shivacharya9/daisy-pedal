# Pedal firmware build. Run from the repo root:
#   make -C firmware EFFECT=tremolo            build
#   make -C firmware EFFECT=tremolo program-dfu  flash over USB (DFU mode)
#   make -C firmware EFFECT=tremolo LOG=1      also print CPU load over USB
#   make -C firmware EFFECT=tremolo STEREO_IN=1  use both inputs
#
# Build libDaisy and DaisySP once first:  make -C lib/libDaisy && make -C lib/DaisySP

EFFECT ?= octave
ROOT := ..

# The effect lives in effects/<name>/ or, for kept experiments, in
# dev/<project>/<name>/ (e.g. EFFECT=octave_terrarium).
EFFECT_HEADER := $(patsubst $(ROOT)/%,%,$(firstword $(wildcard $(ROOT)/effects/$(EFFECT)/effect.h $(ROOT)/dev/*/$(EFFECT)/effect.h)))
ifeq ($(EFFECT_HEADER),)
$(error No effect named '$(EFFECT)': expected effects/$(EFFECT)/effect.h or dev/*/$(EFFECT)/effect.h)
endif

TARGET = $(EFFECT)
# Separate build folder per effect, so switching EFFECT never reuses stale objects.
override BUILD_DIR = build/$(EFFECT)$(if $(filter 1,$(LOG)),-log)$(if $(filter 1,$(STEREO_IN)),-stereo)
$(shell mkdir -p build)

CPP_SOURCES = main.cpp $(ROOT)/hothouse/hothouse.cpp
C_INCLUDES = -I$(ROOT)/core -I$(ROOT)/hothouse -I$(ROOT)
C_DEFS = -DFX_FIRMWARE \
         '-DFX_HEADER="$(EFFECT_HEADER)"' \
         -DFX_CLASS=fx::$(EFFECT)::Effect
ifeq ($(LOG),1)
C_DEFS += -DFX_LOG
endif
# STEREO_IN=1: use both inputs (stereo source, or a stereo effect before
# this one). Default: left input feeds both channels (mono guitar).
ifeq ($(STEREO_IN),1)
C_DEFS += -DFX_STEREO_IN=1
endif
CPP_STANDARD = -std=gnu++17
OPT = -O2

LIBDAISY_DIR = $(ROOT)/lib/libDaisy
DAISYSP_DIR = $(ROOT)/lib/DaisySP
SYSTEM_FILES_DIR = $(LIBDAISY_DIR)/core
include $(SYSTEM_FILES_DIR)/Makefile
