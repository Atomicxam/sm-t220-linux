# Build fuera del árbol, contra ~/t220_kernel/out EN SOLO LECTURA (no se
# compila dentro de ~/t220_kernel). Solo "make"; "make load" existe pero
# NO se ejecuta automáticamente: revisar antes de insmod (o usar
# ../instalar.sh, que tampoco se autoejecuta).
KDIR := $(HOME)/t220_kernel/kernel_samsung_gta7litewifi
ODIR := $(HOME)/t220_kernel/out
PWD  := $(shell pwd)

obj-m := gpu_busy_percent.o

all:
	$(MAKE) -C $(KDIR) O=$(ODIR) ARCH=arm64 CC=clang LD=ld.lld AR=llvm-ar \
		NM=llvm-nm OBJCOPY=llvm-objcopy OBJDUMP=llvm-objdump STRIP=llvm-strip \
		CROSS_COMPILE=aarch64-linux-gnu- CLANG_TRIPLE=aarch64-linux-gnu- \
		M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) O=$(ODIR) ARCH=arm64 M=$(PWD) clean

load:
	@echo "NO: revisar antes de insmod (ver instalar.sh)."
	@exit 1
