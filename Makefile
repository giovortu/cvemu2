# Project: cvemu2
# Makefile modernizzato e semplificato


BINDIR = /usr/local/bin

DEFINES+=PROGRAMRELEASE

CPP  = g++
BIN  = bin/cvemu2
LIBS = -lSDL2 -lz

# CFLAGS include "-Isrc" così i file cpp possono includere gli header senza percorsi complessi
CFLAGS = -std=c++17 -w -g -O2 -Isrc

OBJ  = src/video/tms9918.o src/mem/cvmemory.o src/cpu/cpu6502.o src/pia/6821pia.o \
       src/video/drv9918.o src/font/font.o src/main.o src/audio/sn76496.o \
       src/menu/menu.o src/savestate/savestate.o src/joystick/joystick.o \
       src/keyboard/keyboard.o src/touch/touch_controls.o

.PHONY: all clean install

all: $(BIN)

# Regola generica: spiega a Make come trasformare un .cpp in un .o
%.o: %.cpp
	$(CPP) -c $< -o $@ $(CFLAGS)

$(BIN): $(OBJ)
	@mkdir -p bin
	$(CPP) $(OBJ) -o $(BIN) $(LIBS)

clean:
	rm -f $(OBJ) $(BIN)

install:
	cp $(BIN) $(BINDIR)
