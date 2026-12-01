#include <ulib.h>
#include <stdio.h>

#define PAGE_BYTES 4096
#define DATA_BYTES (4 * PAGE_BYTES)

// 对齐并使用 volatile，确保读写真实触及四个独立用户页。
static volatile unsigned char data[DATA_BYTES] __attribute__((aligned(PAGE_BYTES)));

static unsigned char pattern(int i, int seed)
{
    return (unsigned char)(i * 17 + i / PAGE_BYTES + seed);
}

static void fill(int seed)
{
    for (int i = 0; i < DATA_BYTES; i++) data[i] = pattern(i, seed);
}

static void check(int seed)
{
    for (int i = 0; i < DATA_BYTES; i++) assert(data[i] == pattern(i, seed));
}

static void check_marked(int seed, int slot, unsigned char mark)
{
    for (int i = 0; i < DATA_BYTES; i++)
    {
        unsigned char expected = (i == 0 || i == slot) ? mark : pattern(i, seed);
        assert(data[i] == expected);
    }
}

int main(void)
{
    fill(13);
    int pid = fork();
    assert(pid >= 0);
    if (pid == 0)
    {
        check(13);
        // 三页发生写时分裂，第四页保持共享只读。
        for (int i = 0; i < 3 * PAGE_BYTES; i++) data[i] = pattern(i, 71);
        for (int i = 0; i < DATA_BYTES; i++)
            assert(data[i] == pattern(i, i < 3 * PAGE_BYTES ? 71 : 13));
        exit(21);
    }
    int status = -1;
    assert(waitpid(pid, &status) == 0 && status == 21);
    check(13);

    // 子进程已经回收；第四页此前未分裂，此次写入覆盖单引用恢复路径。
    fill(29);
    check(29);

    pid = fork();
    assert(pid >= 0);
    if (pid == 0)
    {
        check(29);
        int grandchild = fork();
        assert(grandchild >= 0);
        if (grandchild == 0)
        {
            check(29);
            data[0] = 203;
            data[3 * PAGE_BYTES] = 203;
            yield();
            check_marked(29, 3 * PAGE_BYTES, 203);
            exit(31);
        }
        data[0] = 151;
        data[2 * PAGE_BYTES] = 151;
        yield();
        int child_status = -1;
        assert(waitpid(grandchild, &child_status) == 0 && child_status == 31);
        check_marked(29, 2 * PAGE_BYTES, 151);
        exit(41);
    }
    data[0] = 97;
    data[PAGE_BYTES] = 97;
    yield();
    assert(waitpid(pid, &status) == 0 && status == 41);
    check_marked(29, PAGE_BYTES, 97);
    cprintf("cowtest pass.\n");
    return 0;
}
