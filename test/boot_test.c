#include "kthread.h"
#include "proc.h"
#include "sched.h"
#include "svfs.h"
#include "util/string.h"
#include <stdio.h>

const int NUM_INITS = 7;

typedef void (*init_func_t)();
init_func_t init_funcs[] = {
    mem_init,
    buddy_init,
    svfs_init, // mount the disk
    proc_init,
    kthread_init,
    sched_init,
    proc_idleproc_init};

static context_t bootstrap_ctx;

/*
 * Read the shell off the file system and point proc_shell_start at its
 * main(). Returns 0 on success, -1 on failure.
 */
static long load_shell(void)
{
    vnode_t *root = vfs_root_fs.fs_root;
    if (root == NULL)
    {
        fprintf(stderr, "File system did not mount\n");
        return -1;
    }

    vnode_t *shell = NULL;
    if (svfs_lookup(root, "shell", 5, &shell) != 0 || shell == NULL)
    {
        fprintf(stderr, "No \"shell\" in the root directory\n");
        return -1;
    }

    // give the image whole pages
    long npages = (shell->vn_len + PAGE_SIZE - 1) / PAGE_SIZE;
    char *image = page_alloc_n(npages);
    if (image == NULL)
    {
        fprintf(stderr, "Could not allocate %ld pages for the shell\n", npages);
        return -1;
    }

    for (long p = 0; p < npages; p++)
    {
        pframe_t *pf = NULL;
        if (svfs_read_pframe(shell, p, &pf) != 0 || pf == NULL)
        {
            fprintf(stderr, "Failed reading page %ld of the shell\n", p);
            return -1;
        }
        memcpy(image + p * PAGE_SIZE, pf->bytes, PAGE_SIZE);
    }

    proc_shell_start = (void *(*)(long, void *))(image + SHELL_MAIN_OFFSET);

    printf("loaded shell: %ld bytes over %ld pages at %p, main at %p\n",
           shell->vn_len, npages, (void *)image, (void *)proc_shell_start);
    return 0;
}

void *start_initproc(long arg1, void *arg2)
{
    proc_initproc = proc_create("init");
    kthread_t *init_thread = kthread_create(proc_initproc, proc_shell_start, 0, NULL);

    // don't worry about using the scheduling system...
    curproc = proc_initproc;
    curthr = init_thread;

    // we're bypassing the scheduler, so pull init off the run queue ourselves:
    // sched_switch assumes the running thread is never on kt_runq
    spinlock_lock(&kt_runq.tq_lock);
    list_remove_front(&kt_runq.tq_list);
    spinlock_unlock(&kt_runq.tq_lock);
    init_thread->kt_state = KT_ON_CPU;

    context_make_active(&init_thread->kt_ctx);

    return NULL;
}

int main(int argc, char **argv)
{
    // initialize subsystems
    for (int i = 0; i < NUM_INITS; i++)
    {
        init_funcs[i]();
    }

    // init runs the shell, so its code has to be in memory before the
    // thread that will execute it is created
    if (load_shell() != 0)
    {
        return -1;
    }

    void *bootstrap_stack = page_alloc_n(1);
    if (bootstrap_stack == NULL)
    {
        return -1;
    }

    context_setup(&bootstrap_ctx, start_initproc, 0, NULL, bootstrap_stack, PAGE_SIZE, NULL);
    context_switch(&bios_ctx, &bootstrap_ctx); // saves this as the place where bios ctx will restore

    // check if process is running
    if (strcmp(curproc->p_name, "init") != 0)
    {
        fprintf(stderr, "Current process should be init, have %s", curproc->p_name);
    }

    // check if there is only one process
    if (proc_list.size != 1)
    {
        fprintf(stderr, "There should be one process running, there are %ld.\n", proc_list.size);
    }

    // finish initproc and clean up
    initproc_finish();
    proc_cleanup();

    // all processes should be gone!
    if (proc_list.size != 0)
    {
        fprintf(stderr, "There should be no process running, there are %ld.\n", proc_list.size);
    }

    return 0;
}