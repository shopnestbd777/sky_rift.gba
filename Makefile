CC      := arm-none-eabi-gcc
OBJCOPY := arm-none-eabi-objcopy

TARGET  := sky_rift
CFLAGS  := -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -Wall
LDFLAGS := -mcpu=arm7tdmi -mthumb-interwork -nostartfiles -Wl,-T,gba.ld

SRCS_C  := source/main.c
SRCS_S  := source/crt0.s
OBJS    := source/crt0.o source/main.o

all: $(TARGET).gba

$(TARGET).gba: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@
	python3 -c 'data=bytearray(open("$@","rb").read()); data[0x96]=(-0x19-sum(data[0xA0:0xBD]))&0xFF; open("$@","wb").write(data)'

$(TARGET).elf: $(OBJS) gba.ld
	$(CC) $(OBJS) $(LDFLAGS) -o $@

source/main.o: source/main.c
	$(CC) $(CFLAGS) -c $< -o $@

source/crt0.o: source/crt0.s
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET).elf $(TARGET).gba
