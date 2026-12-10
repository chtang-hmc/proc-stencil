# Work Log

## Dec 8

Started working. Tried to compile everything. Realized that I had changed the header files in several of the assignments and now they don't agree. Copied over parts that I added to make sure everything could be compiled.

## Dec 9

Had to change some compilation commands. Seemed like address sanitizer was causing a compiler issue so I removed it for now. Will probably add again if we need to debug.

Added buddy allocator and tests to proc stencil.

Swapped out all of the memory allocation from slab allocation to buddy allocation. We have to directly consider the size of the objects being allocated now. But I guess good thing is we don't need to maintain a bunch of slab allocators any more. The function signatures were basically the same, so nothing needed to be change there in particular. All tests passed so I think this part is fine.

"When we create the processes subsystem in the “boot_test” and “fork_test,” we call the
initialization functions for each of the subsystems. Think about what your subsystems your
buddy allocator and processes needs for their execution. Does the order in which the various
subsystems are initialized matter?"
The order does matter, so we must call mem_init before buddy_init so that memory is properly initialized.
Also we don't really need the line with curproc = proc_initproc because it is NULL anyways. This is probably why our multithread test has init starting with pid 2. Fixed this and changed the tests.

Copied over all of the file system code and MakeFile. Did the slab vs. buddy swap.

My server stopped working so I made a Linux Docker image on my mac to continue do this.

svfs.c needs memcpy and memset. Turns out none of the three versions I have across my repos actually compile. mm's memset does `p = byte` which assigns the pointer instead of writing memory, fs's memcpy has a stray S and an undeclared i, and shell's memset indexes a void\* with size_t not declared. None of them were ever in a Makefile so nothing caught it. Decided not to rite my own. I just declared them in util/string.h with prototypes matching libc and let the C library supply them.

"At what point would we need this to happen if we are setting the main
function of the init process to be the main function of the shell?"
The load has to happen before kthread_create. The thread's entry point gets baked into its context when the context is set up, so the function pointer has to already exist. Order is mount -> lookup -> read into memory -> compute the pointer -> create proc -> create thread.

Added the compilation command for the shell binary. Seems to be working?

Actually it dies at the first fprintf statement. I can't really figure out what's wrong with it... It seems like the shell binary doesn't fit on the the file system completely because it needs 165 blocks but we only have 128 available. So I guess we could just expand the FS? That might be changing the prompt a little bit though. I have no idea how else to do it.
