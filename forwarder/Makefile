DEVKITPRO ?= C:/devkitPro
DEVKITPPC ?= $(DEVKITPRO)/devkitPPC
CC        := $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL   := $(DEVKITPRO)/tools/bin/elf2dol

INCDIR    := $(DEVKITPRO)/libogc/include
LIBDIR    := $(DEVKITPRO)/libogc/lib/wii

CFLAGS    := -O2 -Wall -Wextra -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -I$(INCDIR)
LDFLAGS   := -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -L$(LIBDIR)
LIBS      := -lfat -logc -lm

.PHONY: all clean

all: nintendoesnt_forwarder.dol

build:
	@mkdir -p build

build/main.o: source/main.c | build
	$(CC) $(CFLAGS) -c $< -o $@

build/forwarder.elf: build/main.o
	$(CC) $(LDFLAGS) $< $(LIBS) -o $@

nintendoesnt_forwarder.dol: build/forwarder.elf
	$(ELF2DOL) $< $@

clean:
	rm -rf build nintendoesnt_forwarder.dol
