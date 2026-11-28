ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>/devkitARM")
endif

include $(DEVKITARM)/gba_rules

TARGET      := sky_rift
SOURCES     := source
INCLUDES    := include
DATA        :=

ARCH        := -mthumb -mthumb-interwork
CFLAGS      := -g -Wall -O2 $(ARCH) -I$(DEVKITPRO)/libtonc/include
LDFLAGS     := -g $(ARCH) -L$(DEVKITPRO)/libtonc/lib -ltonc
ASFLAGS     := $(ARCH)

CFILES      := $(wildcard $(SOURCES)/*.c)
OFILES      := $(CFILES:.c=.o)

all: $(TARGET).gba

$(TARGET).gba: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@
	$(DEVKITPRO)/tools/bin/gbafix $@

$(TARGET).elf: $(OFILES)
	$(CC) $(OFILES) $(LDFLAGS) -o $@

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OFILES) $(TARGET).elf $(TARGET).gba
