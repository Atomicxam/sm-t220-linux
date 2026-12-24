# Fase 11, tarea 4: build fuera del árbol, contra ~/t220_kernel/out EN SOLO
# LECTURA (no se compila dentro de ~/t220_kernel). Solo "make"; "make load"
# existe pero NO se ejecuta esta fase (queda para que Corvis/Amaro lo revise
# y decida).
KDIR := $(HOME)/respaldos/t220-invictus-20261224/t220_kernel/kernel_samsung_gta7litewifi
ODIR := /home/acx/t220_build/out
PWD  := $(shell pwd)

obj-m := t220_dma36.o

all:
	$(MAKE) -C $(KDIR) O=$(ODIR) ARCH=arm64 CC=clang LD=ld.lld AR=llvm-ar \
		NM=llvm-nm OBJCOPY=llvm-objcopy OBJDUMP=llvm-objdump STRIP=llvm-strip \
		CROSS_COMPILE=aarch64-linux-gnu- CLANG_TRIPLE=aarch64-linux-gnu- \
		M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) O=$(ODIR) ARCH=arm64 M=$(PWD) clean

# No se usa esta fase; lo reviso yo (Corvis/Amaro) antes de cargarlo.
load:
	@echo "NO: este target no se ejecuta en Fase 11. Revisar antes de insmod."
	@exit 1
