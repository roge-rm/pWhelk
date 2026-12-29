PALMSDK ?= /mnt/scratch/pMail/palm-os-sdk
PALMOS ?= $(PALMSDK)/sdk-4/include
B = build/os5
CC = m68k-palmos-gcc
GCCINC := $(shell $(CC) -print-file-name=include)
CFLAGS = -O2 -mnoshort -Wall -Wno-unknown-pragmas -nostdinc -I$(GCCINC) \
         -I$(PALMOS) -I$(PALMOS)/Core -I$(PALMOS)/Core/System \
         -I$(PALMOS)/Core/UI -I$(PALMOS)/Core/Hardware -I$(PALMOS)/Libraries \
         -I$(PALMOS)/Libraries/PalmOSGlue -I$(PALMOS)/Dynamic -I$(PALMOS)/Extensions \
         -I$(PALMOS)/Extensions/ExpansionMgr \
         -Iarm -DPM_ARM
all: $(B)/pWhelk-os5.prc
ARM_CC = arm-palmos-gcc
AB = $(B)/arm
ARM_OPT = -std=gnu99 -O2 -march=armv4t -mthumb-interwork -fno-pic -ffixed-r9 \
          -ffunction-sections -fdata-sections

ARM_OBJ = $(addprefix $(AB)/,session.o terminal.o telnet.o stack.o)
include arm/ssh.mk

$(B) $(AB):
	mkdir -p $@

$(AB)/%.o: arm/%.c arm/pm_arm.h arm/ssh/api.h ce/terminal.h ce/telnet.h | $(AB)
	$(ARM_CC) $(ARM_OPT) -Ice -c $< -o $@
$(AB)/%.o: ce/%.c ce/%.h | $(AB)
	$(ARM_CC) $(ARM_OPT) -c $< -o $@
$(AB)/%.o: arm/%.s | $(AB)
	arm-palmos-as -march=armv4t -mthumb-interwork $< -o $@

ARM_LD  = arm-palmos-ld --gc-sections
ARM_LIB = $(shell $(ARM_CC) -print-libgcc-file-name)

$(AB)/blob.elf: $(ARM_OBJ) arm/blob.ld
	$(ARM_LD) -T arm/blob.ld -o $@ $(ARM_OBJ) $(ARM_LIB)

$(AB)/blob-high.elf: $(ARM_OBJ) arm/blob.ld
	sed 's/\. = 0;/. = 0x10000000;/' arm/blob.ld > $(AB)/blob-high.ld
	$(ARM_LD) -T $(AB)/blob-high.ld -o $@ $(ARM_OBJ) $(ARM_LIB)

# Linked first, as gas leaves its branches for the linker to fill in.
$(B)/armf0000.bin: $(AB)/cacheflush.o
	arm-palmos-ld -Ttext 0 -e pm_cache_flush -o $(AB)/cacheflush.elf $<
	arm-palmos-objcopy -O binary -j .text $(AB)/cacheflush.elf $@


$(B)/pWhelk: palm/main.c palm/armlet.c palm/armlet.h arm/pm_arm.h | $(B)
	$(CC) $(CFLAGS) -o $@ palm/main.c palm/armlet.c
$(B)/pWhelk-os5.prc: $(B)/pWhelk $(AB)/blob.elf $(AB)/blob-high.elf tools/palmblob.py $(B)/armf0000.bin palm/forms.rcp palm/pWhelk.def VERSION tools/palm-icons.py ce/bitmaps.txt
	python3 tools/palmblob.py $(AB)/blob.elf $(AB)/blob-high.elf $(B)
	python3 tools/palm-icons.py $(B)
	printf "%s\0" "$$(cat VERSION)" > $(B)/tver0001.bin
	pilrc -q palm/forms.rcp $(B)
	build-prc -o $@ palm/pWhelk.def $(B)/pWhelk $(B)/*.bin

.PHONY: portable
portable: $(B)/pWhelk-os5.zip

$(B)/Licences.txt: $(LIBSSH2)/.prepared $(MBED_TLS)/.prepared LICENSE palm.mk
	{ cat LICENSE; printf '\nlibssh2 %s\n' '$(SSH_VERSION)'; cat $(LIBSSH2)/COPYING; \
	  printf '\nMbed TLS %s\n' '$(MBED_VERSION)'; cat $(MBED_TLS)/LICENSE; } > $@

$(B)/pWhelk-os5.zip: $(B)/pWhelk-os5.prc $(B)/Licences.txt README.md tools/palm-seed.py
	python3 -m zipfile -c "$@" $^
