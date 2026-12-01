# Build with devkitARM (provides gba.specs, crt0 and gbafix).
#   docker run --rm -v "$PWD":/work -w /work devkitpro/devkitarm make
TARGET  := jet
CC      := arm-none-eabi-gcc
OBJCOPY := arm-none-eabi-objcopy
SRC     := $(wildcard source/*.c)
OBJ     := $(SRC:source/%.c=build/%.o)
HDR     := $(wildcard include/*.h)
ARCH    := -mthumb -mthumb-interwork
CFLAGS  := $(ARCH) -O2 -Wall -Wextra -std=gnu11 -Iinclude -ffunction-sections -fdata-sections
LDFLAGS := $(ARCH) -specs=gba.specs -Wl,--gc-sections

all: $(TARGET).gba

$(TARGET).gba: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@
	-gbafix $@

$(TARGET).elf: $(OBJ)
	$(CC) $(LDFLAGS) $^ -o $@

build/%.o: source/%.c $(HDR) | build
	$(CC) $(CFLAGS) -c $< -o $@

build:
	mkdir -p build

run: $(TARGET).gba
	mgba $(TARGET).gba

clean:
	rm -rf build $(TARGET).elf $(TARGET).gba

.PHONY: all run clean
