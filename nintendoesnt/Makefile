DEVKITPRO ?= /opt/devkitpro
DEVKITPPC ?= $(DEVKITPRO)/devkitPPC
CC        := $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL   := $(DEVKITPRO)/tools/bin/elf2dol

INCDIR    := $(DEVKITPRO)/libogc/include
LIBDIR    := $(DEVKITPRO)/libogc/lib/wii
BR_INC    := third_party/bearssl/inc
BR_LIB    := third_party/bearssl/libbearssl_wii.a

CFLAGS    := -O3 -Wall -Wextra -Wno-unused-parameter -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float \
             -Isource -I$(BR_INC) -I$(INCDIR)
LDFLAGS   := -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -L$(LIBDIR)
LIBS      := $(BR_LIB) -lwiiuse -lbte -lfat -logc -lm

SRCS      := $(sort $(wildcard source/*.c))
ASMS      := $(sort $(wildcard source/*.S))
OBJS      := $(patsubst source/%.c,build/%.o,$(SRCS)) $(patsubst source/%.S,build/%.o,$(ASMS))

.PHONY: all clean

all: boot.dol

build:
	@mkdir -p build

build/stb_image_impl.o: source/stb_image_impl.c | build
	$(CC) $(CFLAGS) -Wno-unused-function -Wno-sign-compare -Wno-unused-but-set-variable -c $< -o $@

build/%.o: source/%.c | build
	$(CC) $(CFLAGS) -c $< -o $@

build/core_loader.dol: ../kernel/kernel.bin ../loader/loader.dol patch_kernel.py | build
	python patch_kernel.py --kernel-bin ../kernel/kernel.bin --loader ../loader/loader.dol --out $@

build/embedded_core.o: source/embedded_core.S build/core_loader.dol | build
	$(CC) -mrvl -mcpu=750 -meabi -c $< -o $@

build/%.o: source/%.S | build
	$(CC) -mrvl -mcpu=750 -meabi -c $< -o $@

build/nintendoesnt.elf: $(OBJS)
	$(CC) $(LDFLAGS) $(OBJS) $(LIBS) -o $@

boot.dol: build/nintendoesnt.elf
	$(ELF2DOL) $< $@

clean:
	rm -rf build boot.dol
