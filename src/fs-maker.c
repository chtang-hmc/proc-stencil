#include "svfs.h"
#include "dirent.h"

#include <stdio.h>
#include <string.h>

#define SHELL_PATH "sys/shell.bin"
#define SHELL_INODE 1
#define SHELL_FIRST_BLOCK (SV_DATA_START_BLOCK + 1)

static int write_at_block(FILE *f, long block, const void *data, size_t size);

static char shell_data[SV_NDIRECT_BLKS * SV_BLOCK_SIZE];
static long shell_size = 0;   // bytes
static long shell_blocks = 0; // blocks those bytes occupy

// the first block still free once the shell has been placed
static long first_free_block(void)
{
    return SV_FIRST_FREE_BLOCK + shell_blocks;
}

static int read_shell(void)
{
    FILE *f = fopen(SHELL_PATH, "rb");
    if (f == NULL)
    {
        perror("Error opening " SHELL_PATH);
        return -1;
    }

    fseek(f, 0, SEEK_END);
    shell_size = ftell(f);
    rewind(f);

    shell_blocks = (shell_size + SV_BLOCK_SIZE - 1) / SV_BLOCK_SIZE;
    if (shell_blocks > SV_NDIRECT_BLKS)
    {
        fprintf(stderr, "Shell needs %ld blocks, only %d direct are available\n",
                shell_blocks, SV_NDIRECT_BLKS);
        fclose(f);
        return -1;
    }

    // the buffer is a whole number of blocks, so the tail should already be zero padded
    memset(shell_data, 0, sizeof(shell_data));
    if (fread(shell_data, 1, shell_size, f) != (size_t)shell_size)
    {
        fprintf(stderr, "Error reading " SHELL_PATH "\n");
        fclose(f);
        return -1;
    }

    fclose(f);
    return 0;
}

// copy the binary onto the disk one block at a time
static int write_shell(FILE *f)
{
    for (long i = 0; i < shell_blocks; ++i)
    {
        if (write_at_block(f, SHELL_FIRST_BLOCK + i,
                           shell_data + i * SV_BLOCK_SIZE, SV_BLOCK_SIZE) != 0)
        {
            return -1;
        }
    }
    return 0;
}

// seek to the start of a disk block and write size bytes of data there.
// returns 0 on success, -1 on failure
static int write_at_block(FILE *f, long block, const void *data, size_t size)
{
    // find the block
    if (fseek(f, block * SV_BLOCK_SIZE, SEEK_SET) != 0)
    {
        perror("Error seeking in disk image");
        return -1;
    }

    // write at block
    if (fwrite(data, size, 1, f) != 1)
    {
        perror("Error writing to disk image");
        return -1;
    }
    return 0;
}

static int write_superblock(FILE *f)
{
    svfs_super_t super;
    memset(&super, 0, sizeof(super));
    super.svs_magic = SV_MAGIC_NO;
    super.svs_free_inode = SHELL_INODE + 1; // inode 1 now holds the shell
    super.svs_nfree = SV_NUM_DATA_BLOCKS - 1 - shell_blocks;
    super.svs_root_inode = 0;             // pointer to root inode
    super.svs_num_inodes = SV_NUM_INODES; // number of inodes in the system
    super.svs_version = 1;                // version number for consistency

    // fill in free block list
    for (int i = 0; i < SV_NFBLKS_PER_NODE; ++i)
    {
        super.svs_free_blocks[i] = first_free_block() + i;
    }

    return write_at_block(f, SV_SUPER_BLOCK, &super, sizeof(super));
}

static int write_inodes(FILE *f)
{
    for (int i = 0; i < SV_NUM_INODES; ++i)
    {
        svfs_inode_t inode;
        memset(&inode, 0, sizeof(inode));

        // write inode fields
        if (i == 0)
        { // first one is root directory
            inode.svi_mode = SV_MODE_DIRECTORY;
            inode.svi_un.svi_size = 3 * sizeof(dirent_t);
            inode.svi_direct_blocks[0] = SV_DATA_START_BLOCK; // first data block after the inodes
            inode.svi_count = 3;                              // ".", ".." and "shell"
        }
        else if (i == SHELL_INODE)
        { // the shell binary
            inode.svi_mode = SV_MODE_REGULAR;
            inode.svi_un.svi_size = shell_size;
            inode.svi_count = 1; // the one dirent in the root directory
            for (long b = 0; b < shell_blocks; ++b)
            {
                inode.svi_direct_blocks[b] = SHELL_FIRST_BLOCK + b;
            }
        }
        else
        {
            inode.svi_mode = SV_MODE_FREE;
            if (i == SV_NUM_INODES - 1)
            {
                // last inode
                inode.svi_un.svi_next_free = -1;
            }
            else
            {
                inode.svi_un.svi_next_free = i + 1;
            }
        }
        inode.svi_number = i;

        if (write_at_block(f, SV_INODE_START_BLOCK + i, &inode, sizeof(inode)) != 0)
        {
            return -1;
        }
    }
    return 0;
}

static int write_root_dir(FILE *f)
{
    dirent_t entries[3];
    memset(entries, 0, sizeof(entries));

    // 0th entry = "."
    entries[0].d_ino = 0; // root itself
    strcpy(entries[0].d_name, ".");
    entries[0].d_off = sizeof(dirent_t); // where ".." starts, i.e. next entry

    // 1st entry = ".."
    entries[1].d_ino = 0; // root itself since it's its own parent
    strcpy(entries[1].d_name, "..");
    entries[1].d_off = 2 * sizeof(dirent_t); // whatever is after that

    // 2nd entry = the shell binary
    entries[2].d_ino = SHELL_INODE;
    strcpy(entries[2].d_name, "shell");
    entries[2].d_off = 3 * sizeof(dirent_t);

    return write_at_block(f, SV_DATA_START_BLOCK, entries, sizeof(entries));
}

// use a chain of blocks to store the free list
// since we have 128 total blocks and only 30 spots in the free block list
static int write_free_list(FILE *f)
{
    long c = first_free_block() + SV_NFBLKS_PER_NODE - 1; // first block in the chain of blocks
    while (c != 0)
    {
        long array[SV_NFBLKS_PER_NODE];
        memset(array, 0, sizeof(array));
        for (long j = 0; j < SV_NFBLKS_PER_NODE; ++j)
        {
            if (c + 1 + j > SV_LAST_DATA_BLOCK) // stop at last data block
            {
                break;
            }
            array[j] = c + 1 + j;
        }
        if (write_at_block(f, c, array, sizeof(array)) != 0)
        { // error handling
            return -1;
        }
        c = array[SV_NFBLKS_PER_NODE - 1]; // recurse to the next level
    }

    return 0;
}

int main()
{
    // the size has to be known before the superblock and inodes are written
    if (read_shell() != 0)
    {
        return 1;
    }

    FILE *f = fopen("sys/empty-fs.iso", "r+b");
    if (f == NULL)
    {
        perror("Error opening file");
        return 1;
    }

    // write all required parts
    if (write_superblock(f) != 0 ||
        write_inodes(f) != 0 ||
        write_root_dir(f) != 0 ||
        write_free_list(f) != 0 ||
        write_shell(f) != 0)
    {
        fclose(f);
        return 1;
    }

    fclose(f);
    printf("wrote %s: %ld bytes, %ld blocks, inode %d\n",
           SHELL_PATH, shell_size, shell_blocks, SHELL_INODE);
    return 0;
}
