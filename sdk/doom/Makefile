# Build DOOM as a LeactedOS app:   make -C sdk/doom        (needs gcc -m32, ld, python3)
# Result: ../out/doom.lapp  (about 1 MB; put it on a FAT drive together with a .WAD file)
CC = gcc
GCCINC := $(shell gcc -print-file-name=include)
CFLAGS = -m32 -std=gnu11 -Os -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -fno-asynchronous-unwind-tables \
         -fcf-protection=none -mno-sse -mno-mmx -nostdlib -nostdinc -isystem $(GCCINC) -Ilibc -Isrc -w \
         -DNORMALUNIX -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200
OUT = ../out/doomobj
SRCS = $(filter-out src/doomgeneric_%.c,$(wildcard src/*.c))
OBJS = $(SRCS:src/%.c=$(OUT)/%.o) $(OUT)/doomapp.o $(OUT)/libc.o $(OUT)/leact_rt.o

all: ../out/doom.lapp
$(OUT):
	mkdir -p $(OUT)
$(OUT)/%.o: src/%.c | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@
$(OUT)/doomapp.o: doomapp.c ../leact.h | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@
$(OUT)/libc.o: libc.c ../leact.h | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@
$(OUT)/leact_rt.o: ../leact_rt.c | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@
../out/doom.elf: $(OBJS) ../app.ld
	ld -m elf_i386 --no-warn-rwx-segments -nostdlib -q -T ../app.ld $(OBJS) -o $@
../out/doom.lapp: ../out/doom.elf ../../tools/mkapp.py
	python3 ../../tools/mkapp.py $< -o $@ --name "DOOM" --size 512x384 --big
clean:
	rm -rf $(OUT) ../out/doom.elf ../out/doom.lapp
