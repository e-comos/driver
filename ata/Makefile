CC       = x86_64-elf-gcc
LD       = x86_64-elf-ld
OBJCOPY  = x86_64-elf-objcopy
HOSTCC   ?= cc
PREFIX   ?= $(HOME)/.local/eclib
ECLIB_INCLUDE ?= ../../ECLib/include
ECLIB_LIB     ?= ../../ECLib/lib

CFLAGS   = -ffreestanding -fno-pie -fno-stack-protector -mno-red-zone \
           -Wall -Wextra -O2 -I$(ECLIB_INCLUDE) -I.
LDFLAGS  = -nostdlib -T linker.ld -L$(ECLIB_LIB)
LDLIBS   = -leclib

TARGET = ata.bin
OBJS = ata.o

.PHONY: all clean test

all: $(TARGET)

ata.o: ata.c ata_protocol.h $(ECLIB_INCLUDE)/eclib/ata_protocol.h
	$(CC) $(CFLAGS) -c $< -o $@

ata.elf: $(OBJS) linker.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)

$(TARGET): ata.elf
	$(OBJCOPY) -O binary $< $@

test: test_protocol
	./test_protocol

test_protocol: tests/test_protocol.c ata_protocol.h $(ECLIB_INCLUDE)/eclib/ata_protocol.h
	$(HOSTCC) -std=c99 -Wall -Wextra -Werror -I. -I$(ECLIB_INCLUDE) $< -o $@

clean:
	rm -f ata.o ata.elf ata.bin test_protocol
