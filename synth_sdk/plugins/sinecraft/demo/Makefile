SDK := ../../..
OUT := $(SDK)/harness/out/sinecraft
BIN := $(OUT)/sinecraft-demo
SRC := main.c audio.c panel.c ../sinecraft.c ../sinecraft_screen.c
CPPFLAGS += -DOP1_HOST -I.. -I$(SDK) $(shell pkg-config --cflags sdl2 cairo)
CFLAGS += -std=gnu11 -O2 -Wall -Wextra
LDLIBS += $(shell pkg-config --libs sdl2 cairo) -lm

.PHONY: all run previews check
all: $(BIN)
$(BIN): $(SRC) demo.h ../sinecraft.h $(SDK)/op1_plugin.h $(SDK)/harness/op1_host.h Makefile
	mkdir -p $(OUT)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SRC) -o $@ $(LDFLAGS) $(LDLIBS)

run: $(BIN)
	$(BIN)
previews: $(BIN)
	$(BIN) --preview $(OUT)
check: $(BIN)
	python3 ../tests/check_svg.py
	SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy $(BIN) --check
