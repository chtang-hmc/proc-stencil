CC = gcc
FLAGS = -Og -g -Wall -fcommon
LIBFLAGS = -c
INCLUDE = -I. -Iinclude

# DEVS = mem disk cpu
DEVS = mem
UTILS = spinlock list string
ALLOCS = buddyallocator
LIBS = proc kthread context sched
ALL = $(DEVS) $(UTILS) $(ALLOCS) $(LIBS)

# DEVOBJS = bin/mem.o bin/disk.o bin/cpu.o
DEVOBJS = bin/mem.o
UTILOBJS = bin/spinlock.o bin/list.o bin/string.o
ALLOCOBJS = bin/buddy_allocator.o
LIBOBJS = bin/proc.o bin/kthread.o bin/context.o bin/sched.o
ALLOBJS = $(DEVOBJS) $(UTILOBJS) $(ALLOCOBJS) $(LIBOBJS)

FSDEVS = disk
FSLIBS = svfs mobj namev vnode
FSOBJS = bin/disk.o bin/svfs.o bin/mobj.o bin/namev.o bin/vnode.o
FSALL = $(FSDEVS) $(FSLIBS)

mem:
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) sys/mem/mem.c -o bin/mem.o

spinlock:
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) util/spinlock.c -o bin/spinlock.o

list:
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) util/list.c -o bin/list.o

string:
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) util/string.c -o bin/string.o

slaballocator:
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) src/slab_allocator.c -o bin/slab_allocator.o

buddyallocator:
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) src/buddy_allocator.c -o bin/buddy_allocator.o

proc: $(UTILS) $(ALLOCS)
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE)  $(UTILOBJS) $(ALLOCOBJS) src/proc.c -o bin/proc.o

kthread: $(UTILS) $(ALLOCS)
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) $(UTILOBJS) $(ALLOCOBJS) src/kthread.c -o bin/kthread.o

context: $(UTILS) $(ALLOCS)
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) $(UTILOBJS) $(ALLOCOBJS) src/context.c -o bin/context.o

sched: $(UTILS) $(ALLOCS)
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) $(UTILOBJS) $(ALLOCOBJS) src/sched.c -o bin/sched.o

boottest: $(ALL) $(FSALL)
	$(CC) $(FLAGS) $(INCLUDE) $(ALLOBJS) $(FSOBJS) test/boot_test.c -o bin/boot_test

forktest: $(ALL)
	$(CC) $(FLAGS) $(INCLUDE) $(ALLOBJS) test/fork_test.c -o bin/fork_test

multithreadtest: $(ALL)
	$(CC) $(FLAGS) $(INCLUDE) $(ALLOBJS) test/multithread_test.c -o bin/multithread_test

buddytest:
	$(CC) $(FLAGS) $(INCLUDE) test/buddy_test.c src/buddy_allocator.c sys/mem/mem.c -o bin/buddy_test

# file system compilation commands

disk:
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) sys/disk/disk.c -o bin/disk.o

svfs:
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) src/svfs.c -o bin/svfs.o

mobj:
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) src/mobj.c -o bin/mobj.o

namev:
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) src/namev.c -o bin/namev.o

vnode:
	$(CC) $(FLAGS) $(LIBFLAGS) $(INCLUDE) src/vnode.c -o bin/vnode.o

fsobjs: $(FSALL)

fsmaker:
	$(CC) $(FLAGS) $(INCLUDE) src/fs-maker.c -o bin/fs-maker

fscheck:
	$(CC) $(FLAGS) $(INCLUDE) test/fs-check.c -o bin/fs-check

emptyiso:
	dd if=/dev/zero bs=4096 count=161 of=sys/empty-fs.iso

SHELL_SRC = ../shell-stencil

# I had no idea how to compile so I asked AI to write the MakeFile for me
# it magically worked so I just copied it over
shellbin:
	$(CC) -Wno-builtin-declaration-mismatch -g -O0 -I$(SHELL_SRC) -I$(SHELL_SRC)/include -fcommon -fno-pie -no-pie -fno-stack-protector -z execstack $(SHELL_SRC)/util/string.c $(SHELL_SRC)/src/exec.c $(SHELL_SRC)/src/input.c $(SHELL_SRC)/test/shell.c -o sys/shell.bin
	objdump -d sys/shell.bin | grep " <main>:"

fs: emptyiso fsmaker
	./bin/fs-maker

fstest: fs fscheck
	./bin/fs-check

clean:
	rm -f bin/*
