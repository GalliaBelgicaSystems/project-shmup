# Build with devkitARM (provides gba.specs, crt0 and gbafix).
#   docker run --rm -v "$PWD":/work -w /work devkitpro/devkitarm make
TARGET  := build/jet
CC      := arm-none-eabi-gcc
OBJCOPY := arm-none-eabi-objcopy
SRC     := $(wildcard source/*.c)
OBJ     := $(SRC:source/%.c=build/%.o)
HDR     := $(wildcard include/*.h)
ARCH    := -mcpu=arm7tdmi -mtune=arm7tdmi -mthumb -mthumb-interwork
WARN    := -Wall -Wextra -Wshadow -Wundef -Wstrict-prototypes -Wmissing-prototypes
CFLAGS  := $(ARCH) -O2 $(WARN) -std=gnu11 -Iinclude -ffunction-sections -fdata-sections
LDFLAGS := $(ARCH) -specs=gba.specs -Wl,--gc-sections

all: $(TARGET).gba

$(TARGET).gba: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@
	-gbafix $@

$(TARGET).elf: $(OBJ) | build
	$(CC) $(LDFLAGS) $^ -o $@

build/%.o: source/%.c $(HDR) | build
	$(CC) $(CFLAGS) -c $< -o $@

build:
	mkdir -p build

run: $(TARGET).gba
	mgba $(TARGET).gba

clean:
	rm -rf build

.PHONY: all run clean
