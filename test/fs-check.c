#include "svfs.h"
#include "dirent.h"

#include <stdio.h>
#include <string.h>

// disk layout written out from the HW3 spec, so the test doesn't rely on the
// constants fs-maker uses: [superblock][32 inodes, one per block][128 data blocks]
#define NUM_INODES 32
#define NUM_DATA_BLOCKS 128
#define NUM_BLOCKS 161       // every block on the disk
#define INODE_START_BLOCK 1  // the first inode lives in block 1
#define DATA_START_BLOCK 33  // first data block, which root uses
#define FIRST_FREE_BLOCK 34  // first data block after root's
#define LAST_BLOCK 160       // last block on the disk
#define LONGS_PER_BLOCK (SV_BLOCK_SIZE / (long)sizeof(long))

static int failures = 0;

// how inodes are laid out on this disk, found by find_inode_layout
static long first_inode; // number of the first inode (0 or 1), which is root's
static int number_slot;  // which long in an inode block holds svi_number

// the inode fields the test looks at. groups may add fields to svfs_inode_t
// (like a mode), so the test doesn't use it. it only assumes the stencil's
// field order: next free/size, number, count, direct blocks
typedef struct inode_view
{
    long next_free_or_size;
    long number;
    long count;
    long direct0;
} inode_view_t;

// count a failed check (ok is 0)
static void check(int ok)
{
    if (!ok)
    {
        ++failures;
    }
}

// seek to the start of a disk block and read size bytes from there into data.
// returns 0 on success, -1 on failure
static int read_at_block(FILE *f, long block, void *data, size_t size)
{
    // find the block
    if (fseek(f, block * SV_BLOCK_SIZE, SEEK_SET) != 0)
    {
        perror("Error seeking in disk image");
        return -1;
    }

    // read from block
    if (fread(data, size, 1, f) != 1)
    {
        perror("Error reading from disk image");
        return -1;
    }
    return 0;
}

static int read_super(FILE *f, svfs_super_t *super)
{
    memset(super, 0, sizeof(*super));
    return read_at_block(f, SV_SUPER_BLOCK, super, sizeof(*super));
}

static int valid_inode(long n)
{
    return n >= first_inode && n < first_inode + NUM_INODES;
}

// read inode n's whole block as longs
static int read_inode_block(FILE *f, long n, long *blk)
{
    return read_at_block(f, INODE_START_BLOCK + (n - first_inode), blk,
                         SV_BLOCK_SIZE);
}

static int read_inode(FILE *f, long n, inode_view_t *inode)
{
    long blk[LONGS_PER_BLOCK];
    if (read_inode_block(f, n, blk) != 0)
    { // error out
        return -1;
    }
    inode->next_free_or_size = blk[number_slot - 1];
    inode->number = blk[number_slot];
    inode->count = blk[number_slot + 1];
    inode->direct0 = blk[number_slot + 2];
    return 0;
}

// root is the first inode (spec 2.3), which tells us if inodes start at 0 or 1.
// svi_number is the one slot where every inode block holds its own number.
// returns 0 if found, -1 if not
static int find_inode_layout(FILE *f)
{
    svfs_super_t super;
    if (read_super(f, &super) != 0)
    { // error out
        return -1;
    }
    first_inode = super.svs_root_inode;

    long blk[LONGS_PER_BLOCK];
    for (int slot = 1; slot < LONGS_PER_BLOCK - 2; ++slot)
    {
        int matches = 1;
        for (long n = first_inode; n < first_inode + NUM_INODES && matches; ++n)
        {
            if (read_inode_block(f, n, blk) != 0)
            { // error out
                return -1;
            }
            matches = blk[slot] == n;
        }
        if (matches)
        {
            number_slot = slot;
            return 0;
        }
    }
    printf("    no inode field holds the inode's own number\n");
    return -1;
}

// test 1: the superblock's fields match
static int test_superblock(FILE *f)
{
    svfs_super_t super;
    if (read_super(f, &super) != 0)
    { // error out
        return -1;
    }

    long root = super.svs_root_inode;
    check(super.svs_magic == SV_MAGIC_NO);
    check(super.svs_num_inodes == NUM_INODES);
    check(root == 0 || root == 1);
    check(super.svs_free_inode > root && super.svs_free_inode < root + NUM_INODES);
    check(super.svs_nfree == NUM_DATA_BLOCKS - 1);
    return 0;
}

// test 2: check inode free list
static int test_inode_free_list(FILE *f)
{
    svfs_super_t super;
    if (read_super(f, &super) != 0)
    { // error out
        return -1;
    }

    int seen[NUM_INODES] = {0};
    int count = 0;
    int bad = 0;

    // the list ends at -1, or at 0 if inodes start at 1
    long n = super.svs_free_inode;
    while (n != -1 && !(n == 0 && first_inode == 1))
    {
        if (!valid_inode(n))
        {
            printf("    inode %ld is out of range\n", n);
            bad = 1;
            break;
        }
        if (seen[n - first_inode])
        {
            printf("    inode %ld appears twice (cycle)\n", n);
            bad = 1;
            break;
        }
        seen[n - first_inode] = 1;
        ++count;

        inode_view_t inode;
        if (read_inode(f, n, &inode) != 0)
        { // error out
            return -1;
        }
        n = inode.next_free_or_size;
    }

    check(!bad);
    check(count == NUM_INODES - 1);
    check(!seen[super.svs_root_inode - first_inode]);
    return 0;
}

// test 3: test free block list
// the superblock lists 29 free blocks, and its last slot points to a block
// that tracks the rest. the spec doesn't say how that block is laid out, so
// any data block number in it counts as listed, and a listed block that isn't
// all zeros (a fresh free block would be) is read as another list block
static int test_block_free_list(FILE *f)
{
    svfs_super_t super;
    if (read_super(f, &super) != 0)
    { // error out
        return -1;
    }

    int seen[NUM_BLOCKS] = {0};
    long found = 0;
    int list_blocks = 0;
    int bad = 0;

    // blocks still to read as list blocks
    long todo[NUM_BLOCKS];
    int ntodo = 0;

    // slots 0 to 28 are free blocks and the last slot is a list block;
    // 0 means an empty slot
    for (int j = 0; j < SV_NFBLKS_PER_NODE; ++j)
    {
        long b = super.svs_free_blocks[j];
        if (b == 0)
        {
            continue;
        }
        if (b < FIRST_FREE_BLOCK || b > LAST_BLOCK)
        {
            printf("    block %ld is not a free data block\n", b);
            bad = 1;
        }
        else if (seen[b])
        {
            printf("    block %ld appears twice\n", b);
            bad = 1;
        }
        else
        {
            seen[b] = 1;
            ++found;
        }
    }
    long first_list = super.svs_free_blocks[SV_NFBLKS_PER_NODE - 1];
    if (first_list >= FIRST_FREE_BLOCK && first_list <= LAST_BLOCK)
    {
        todo[ntodo++] = first_list;
    }

    while (ntodo > 0)
    {
        long list[LONGS_PER_BLOCK];
        if (read_at_block(f, todo[--ntodo], list, sizeof(list)) != 0)
        { // error out
            return -1;
        }
        ++list_blocks;

        for (long j = 0; j < LONGS_PER_BLOCK; ++j)
        {
            long b = list[j];
            if (b < FIRST_FREE_BLOCK || b > LAST_BLOCK || seen[b])
            {
                continue;
            }
            seen[b] = 1;
            ++found;

            // a non-empty free block must be tracking more free blocks
            long contents[LONGS_PER_BLOCK];
            if (read_at_block(f, b, contents, sizeof(contents)) != 0)
            { // error out
                return -1;
            }
            for (long k = 0; k < LONGS_PER_BLOCK; ++k)
            {
                if (contents[k] != 0)
                {
                    todo[ntodo++] = b;
                    break;
                }
            }
        }
    }

    int missing = 0;
    for (long b = FIRST_FREE_BLOCK; b <= LAST_BLOCK; ++b)
    {
        if (!seen[b])
        {
            printf("    block %ld is never reached\n", b);
            missing = 1;
        }
    }

    check(!bad);
    check(!missing);
    check(found == super.svs_nfree);
    check(list_blocks >= 1);
    return 0;
}

// test 4: root is a directory and holds "." and ".."
static int test_root_dir(FILE *f)
{
    svfs_super_t super;
    if (read_super(f, &super) != 0)
    { // error out
        return -1;
    }

    long root = super.svs_root_inode;
    inode_view_t inode;
    if (read_inode(f, root, &inode) != 0)
    { // error out
        return -1;
    }
    check(inode.next_free_or_size >= 2 * (long)sizeof(dirent_t) &&
          inode.next_free_or_size <= SV_BLOCK_SIZE);
    check(inode.count >= 1);
    check(inode.direct0 == DATA_START_BLOCK);

    dirent_t entries[2];
    memset(entries, 0, sizeof(entries));
    if (read_at_block(f, DATA_START_BLOCK, entries, sizeof(entries)) != 0)
    { // error out
        return -1;
    }
    check(strcmp(entries[0].d_name, ".") == 0 && entries[0].d_ino == root);
    check(strcmp(entries[1].d_name, "..") == 0 && entries[1].d_ino == root);
    check(entries[0].d_off == (long)sizeof(dirent_t) &&
          entries[1].d_off == 2 * (long)sizeof(dirent_t));
    return 0;
}

int main()
{
    FILE *f = fopen("sys/empty-fs.iso", "rb");
    if (f == NULL)
    {
        perror("Error opening file");
        return 1;
    }

    if (test_superblock(f) != 0 ||
        test_block_free_list(f) != 0)
    {
        fclose(f);
        return 1;
    }

    // the inode and root tests need to know where the inode fields are
    if (find_inode_layout(f) != 0)
    {
        ++failures;
    }
    else if (test_inode_free_list(f) != 0 ||
             test_root_dir(f) != 0)
    {
        fclose(f);
        return 1;
    }

    fclose(f);

    if (failures > 0)
    {
        printf("%d check(s) FAILED\n", failures);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
