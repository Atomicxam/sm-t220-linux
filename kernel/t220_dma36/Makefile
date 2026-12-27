KDIR := $(HOME)/t220_kernel/kernel_samsung_gta7litewifi
ODIR := $(HOME)/t220_kernel/out
PWD  := $(shell pwd)

obj-m := t220_dma36.o

all:
	$(MAKE) -C $(KDIR) O=$(ODIR) ARCH=arm64 CC=clang LD=ld.lld AR=llvm-ar \
		NM=llvm-nm OBJCOPY=llvm-objcopy OBJDUMP=llvm-objdump STRIP=llvm-strip \
		CROSS_COMPILE=aarch64-linux-gnu- CLANG_TRIPLE=aarch64-linux-gnu- \
		M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) O=$(ODIR) ARCH=arm64 M=$(PWD) clean

