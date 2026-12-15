# One-word commands for everyday work. Run `make help`.
EFFECT ?= passthrough
IN ?= audio/pluck.wav
ARGS ?=

.PHONY: help host test sounds render listen-all new libs firmware flash flash-log clean

help:
	@echo "Desktop (no hardware needed):"
	@echo "  make test                      build and run all tests"
	@echo "  make sounds                    write test WAVs to audio/"
	@echo "  make render EFFECT=delay ARGS='--k1 0.3 --k2 0.6'"
	@echo "                                 -> audio/out/delay.wav"
	@echo "  make listen-all                render every effect at default settings"
	@echo "  make new NAME=fuzz             scaffold effects/fuzz/"
	@echo "Pedal:"
	@echo "  make libs                      build libDaisy + DaisySP for ARM (once)"
	@echo "  make firmware EFFECT=delay     build firmware/build/delay/delay.bin"
	@echo "  make flash EFFECT=delay        flash over USB (pedal in DFU mode)"
	@echo "  make flash-log EFFECT=delay    flash a build that prints CPU load"

host:
	cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
	cmake --build build -j

test: host
	./build/fxtests

sounds: host
	mkdir -p audio
	./build/fxgen audio

render: host
	@test -f $(IN) || $(MAKE) sounds
	mkdir -p audio/out
	./build/fxrender $(EFFECT) $(IN) audio/out/$(EFFECT).wav $(ARGS)

listen-all: host
	@test -f $(IN) || $(MAKE) sounds
	mkdir -p audio/out
	@for e in $$(ls effects | grep -v '^_'); do \
	  ./build/fxrender $$e $(IN) audio/out/$$e.wav --tail 2 | head -1; done

new:
	@test -n "$(NAME)" || (echo "usage: make new NAME=my_effect" && exit 1)
	python3 tools/new_effect.py $(NAME)

libs:
	$(MAKE) -C lib/libDaisy
	$(MAKE) -C lib/DaisySP

firmware:
	$(MAKE) -C firmware EFFECT=$(EFFECT)

flash:
	$(MAKE) -C firmware EFFECT=$(EFFECT) program-dfu

flash-log:
	$(MAKE) -C firmware EFFECT=$(EFFECT) LOG=1 program-dfu

clean:
	rm -rf build firmware/build audio/out
