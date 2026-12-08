CC      = gcc
CFLAGS  = -Wall -Wextra -O2

all: libimpl1.so libimpl2.so prog1 prog2

# Динамические библиотеки (-fPIC - позиционно-независимый код, -shared - собрать .so)
libimpl1.so: impl1.c contract.h
	$(CC) $(CFLAGS) -fPIC -shared -o $@ impl1.c -lm

libimpl2.so: impl2.c contract.h
	$(CC) $(CFLAGS) -fPIC -shared -o $@ impl2.c -lm

# Программа №1: линковка с библиотекой на этапе компиляции (rpath=$ORIGIN - искать .so рядом с программой)
prog1: main1.c input.h contract.h libimpl1.so
	$(CC) $(CFLAGS) -o $@ main1.c -L. -limpl1 -Wl,-rpath,'$$ORIGIN'

# Программа №2: библиотеки не указываются, грузятся через dlopen
prog2: main2.c input.h contract.h
	$(CC) $(CFLAGS) -o $@ main2.c -ldl

clean:
	rm -f libimpl1.so libimpl2.so prog1 prog2
