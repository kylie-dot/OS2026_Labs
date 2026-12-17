#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <sched_bench.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <riscv.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);
static int init_main(void *arg);

//lab6 function1-1 2413497 update alloc_proc
//lab4 2413497

//lab5 function2 2413497 update alloc_proc
static struct proc_struct *
alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(*proc));
    if (proc == NULL)
    {
        return NULL;
    }

    // 清零运行时状态，包括退出码、等待状态和进程树链接。
    memset(proc, 0, sizeof(*proc));
    proc->state = PROC_UNINIT;
    proc->pid = -1;
    proc->pgdir = boot_pgdir_pa;
    list_init(&proc->list_link);
    list_init(&proc->hash_link);

    proc->rq = NULL;
    list_init(&proc->run_link);
    skew_heap_init(&proc->lab6_run_pool);
    proc->lab6_priority = 1;
    return proc;
}

// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}



// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}


//lab5 function2 2413497 update kernel_thread
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    tf.epc = (uintptr_t)kernel_thread_entry;
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE;
    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}

// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}



//lab5 function3 2411333 update copy_mm
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *oldmm = current->mm;
    if (oldmm == NULL) return 0;    //当前是内核线程，没有用户空间
    if (clone_flags & CLONE_VM)     //同一进程内创建共享地址空间的线程
    {
        mm_count_inc(oldmm);
        proc->mm = oldmm;
        proc->pgdir = PADDR(oldmm->pgdir);
        return 0;
    }
    struct mm_struct *mm = mm_create();
    if (mm == NULL) return -E_NO_MEM;
    if (setup_pgdir(mm) != 0)
    {
        mm_destroy(mm);
        return -E_NO_MEM;
    }
    lock_mm(oldmm);    //互斥锁保护下复制
    int ret = dup_mmap(mm, oldmm);
    unlock_mm(oldmm);
    if (ret != 0)
    {
        // dup_mmap 已插入的 VMA 也覆盖分配失败处，可统一逆序回收。
        exit_mmap(mm);
        put_pgdir(mm);
        mm_destroy(mm);
        return ret;
    }
    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;
}



//lab5 function2 2413497

// 回收尚未启用或已无进程引用的地址空间。
static void
release_exec_mm(struct mm_struct *mm)
{
    assert(mm_count(mm) == 0);

    // 用一个覆盖整个用户空间的范围调用 exit_mmap，确保 Sv39 回收时能一并
    // 遍历同一目录下的页表，包括装载中途分配的页表。原有 VMA 仍由 mm 管理。
    struct mm_struct user_pages = { .pgdir = mm->pgdir };
    struct vma_struct user_range = { .vm_start = USERBASE, .vm_end = USERTOP };
    list_init(&user_pages.mmap_list);
    list_add(&user_pages.mmap_list, &user_range.list_link);
    exit_mmap(&user_pages);

    // exit_range 遇到映射空洞时会保留中间级页目录。此时其下的末级页表
    // 已经回收，可以释放剩余的中间级目录页。
    for (uintptr_t addr = USERBASE; addr < USERTOP;
         addr = ROUNDDOWN(addr, PDSIZE) + PDSIZE)
    {
        pde_t *pdep = &mm->pgdir[PDX1(addr)];
        if (*pdep & PTE_V)
        {
            free_page(pde2page(*pdep));
            *pdep = 0;
        }
    }
    put_pgdir(mm);
    mm_destroy(mm);
}

static int
load_icode(unsigned char *binary, size_t size)
{
    assert(current->mm == NULL);

    // 内嵌映像和用户传入的映像都可能未对齐。先把头部复制到对齐的局部变量，
    // 并在读取程序头表前校验整个表的范围。
    enum { ELFCLASS64 = 2, ELFDATA2LSB = 1, EV_CURRENT = 1, ET_EXEC = 2, EM_RISCV = 243 };
    struct elfhdr elf;
    if (size < sizeof(elf))
    {
        return -E_INVAL_ELF;
    }
    memcpy(&elf, binary, sizeof(elf));
    // elf.h 将魔数之后的 ELF 标识字节放在 e_elf 数组中。
    if (elf.e_magic != ELF_MAGIC || elf.e_elf[0] != ELFCLASS64 ||
        elf.e_elf[1] != ELFDATA2LSB || elf.e_elf[2] != EV_CURRENT ||
        elf.e_type != ET_EXEC || elf.e_machine != EM_RISCV ||
        elf.e_version != EV_CURRENT || elf.e_ehsize != sizeof(elf) ||
        elf.e_phentsize != sizeof(struct proghdr) ||
        elf.e_phoff < sizeof(elf) || elf.e_phoff > size ||
        elf.e_phnum > (size - elf.e_phoff) / sizeof(struct proghdr) ||
        (elf.e_entry & 1))
    {
        return -E_INVAL_ELF;
    }

    struct mm_struct *mm = mm_create();
    if (mm == NULL)
    {
        return -E_NO_MEM;
    }
    int ret = setup_pgdir(mm);
    if (ret != 0)
    {
        mm_destroy(mm);
        return ret;
    }

    const uintptr_t stack_bottom = USTACKTOP - USTACKSIZE;
    bool entry_found = 0;
    for (size_t i = 0; i < elf.e_phnum; i++)
    {
        struct proghdr ph;
        memcpy(&ph, binary + elf.e_phoff + i * sizeof(ph), sizeof(ph));
        if (ph.p_type != ELF_PT_LOAD)
        {
            continue;
        }

        // 用剩余长度校验文件范围和虚拟地址范围，避免计算末地址时溢出。
        // 为用户栈及其守卫页保留完整的地址区间。
        ret = -E_INVAL_ELF;
        if (ph.p_filesz > ph.p_memsz || ph.p_offset > size ||
            ph.p_filesz > size - ph.p_offset)
        {
            goto failed;
        }
        if (ph.p_memsz == 0)
        {
            continue;
        }
        if (ph.p_va < USERBASE || ph.p_va >= stack_bottom ||
            ph.p_memsz > stack_bottom - ph.p_va)
        {
            goto failed;
        }

        uint32_t vm_flags = 0;
        uint32_t perm = PTE_U;
        if (ph.p_flags & ELF_PF_R)
        {
            vm_flags |= VM_READ;
            perm |= PTE_R;
        }
        if (ph.p_flags & ELF_PF_W)
        {
            vm_flags |= VM_WRITE;
            perm |= PTE_R | PTE_W; // Sv39 要求可写的叶页表项同时置读权限位。
        }
        uintptr_t end = ph.p_va + ph.p_memsz;
        if (ph.p_flags & ELF_PF_X)
        {
            vm_flags |= VM_EXEC;
            perm |= PTE_X;
            if (ph.p_va <= elf.e_entry && elf.e_entry < end)
            {
                entry_found = 1;
            }
        }
        if (vm_flags == 0)
        {
            goto failed;
        }

        // VMA 按页对齐且互不重叠。插入前检查整个区间，覆盖新段完全包含
        // 已有段的情况。
        uintptr_t page_start = ROUNDDOWN(ph.p_va, PGSIZE);
        uintptr_t page_end = ROUNDUP(end, PGSIZE);
        list_entry_t *list = &mm->mmap_list;
        for (list_entry_t *le = list_next(list); le != list; le = list_next(le))
        {
            struct vma_struct *vma = le2vma(le, list_link);
            if (vma->vm_start >= page_end)
            {
                break;
            }
            if (vma->vm_end > page_start)
            {
                goto failed;
            }
        }
        ret = mm_map(mm, ph.p_va, ph.p_memsz, vm_flags, NULL);
        if (ret != 0)
        {
            goto failed;
        }

        // 通过内核映射写入页面，用户页表中的代码段仍可保持只读。
        // 先清零整页，再复制文件内容，使 BSS 和页内未使用的字节都为零。
        const unsigned char *src = binary + ph.p_offset;
        size_t remaining = ph.p_filesz;
        for (uintptr_t va = page_start; va < page_end; va += PGSIZE)
        {
            struct Page *page = pgdir_alloc_page(mm->pgdir, va, perm);
            if (page == NULL)
            {
                ret = -E_NO_MEM;
                goto failed;
            }
            unsigned char *dst = page2kva(page);
            memset(dst, 0, PGSIZE);
            if (remaining != 0)
            {
                size_t offset = (va == page_start) ? PGOFF(ph.p_va) : 0;
                size_t count = PGSIZE - offset;
                if (count > remaining)
                {
                    count = remaining;
                }
                memcpy(dst + offset, src, count);
                src += count;
                remaining -= count;
            }
        }
    }
    if (!entry_found)
    {
        ret = -E_INVAL_ELF;
        goto failed;
    }

    // 栈底守卫页留在 VMA 和页表之外，可用栈区从紧接其上的一页开始。
    // 这里用 VMA 边界保护守卫页。VM_STACK 会让 user_mem_check 额外
    // 拒绝写入 VMA 的第一页，而该页属于可用栈区。
    const uintptr_t stack_start = stack_bottom + PGSIZE;
    ret = mm_map(mm, stack_start, USTACKTOP - stack_start, VM_READ | VM_WRITE, NULL);
    if (ret != 0)
    {
        goto failed;
    }
    // 进入用户态前映射并清零全部可用栈页，权限为用户态可读写。
    for (uintptr_t va = stack_start; va < USTACKTOP; va += PGSIZE)
    {
        struct Page *page = pgdir_alloc_page(mm->pgdir, va, PTE_U | PTE_R | PTE_W);
        if (page == NULL)
        {
            ret = -E_NO_MEM;
            goto failed;
        }
        memset(page2kva(page), 0, PGSIZE);
    }

    // 等所有映射建立成功后，再提交并启用新的地址空间。
    mm_count_inc(mm);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    lsatp(current->pgdir);
    flush_tlb();
    asm volatile("fence.i" ::: "memory");

    // sret 根据 SPP 返回用户态，并从 SPIE 恢复中断状态。保留 SUM 供系统调用
    // 访问用户缓冲区，清除 SIE 以免恢复寄存器时被中断打断。
    struct trapframe *tf = current->tf;
    uintptr_t status = tf->status;
    memset(tf, 0, sizeof(*tf));
    tf->gpr.sp = USTACKTOP;
    tf->epc = elf.e_entry;
    tf->status = (status & ~(SSTATUS_SPP | SSTATUS_SIE)) | SSTATUS_SPIE | SSTATUS_SUM;
    return 0;

failed:
    release_exec_mm(mm);
    return ret;
}

int
do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    struct mm_struct *old_mm = current->mm;
    bool replacing = old_mm != NULL;
    char proc_name[PROC_NAME_LEN + 1] = {0};
    if (len > PROC_NAME_LEN)
    {
        len = PROC_NAME_LEN;
    }
    if (len != 0 && !copy_from_user(old_mm, proc_name, name, len, 0))
    {
        return -E_INVAL;
    }

    struct Page *image_pages = NULL;
    size_t image_npages = 0;
    if (replacing)
    {
        // SYS_exec 传入的映像可能位于即将解除的用户映射中。按实际需要的
        // 页数分配缓冲区，先复制映像再解除旧映射。
        if (!user_mem_check(old_mm, (uintptr_t)binary, size, 0))
        {
            return -E_INVAL;
        }
        image_npages = ROUNDUP(size, PGSIZE) / PGSIZE;
        image_pages = alloc_pages(image_npages);
        if (image_pages == NULL)
        {
            return -E_NO_MEM;
        }
        unsigned char *image = page2kva(image_pages);
        memcpy(image, binary, size);
        binary = image;

        // 先让 CPU 切回启动页表，再释放旧页表。
        bool intr_flag;
        local_intr_save(intr_flag);
        current->mm = NULL;
        current->pgdir = boot_pgdir_pa;
        lsatp(boot_pgdir_pa);
        flush_tlb();
        int users = mm_count_dec(old_mm);
        local_intr_restore(intr_flag);
        if (users == 0)
        {
            release_exec_mm(old_mm);
        }
    }

    int ret = load_icode(binary, size);
    if (image_pages != NULL)
    {
        free_pages(image_pages, image_npages);
    }
    if (ret != 0)
    {
        // 旧映像已解除时，装载失败必须退出进程。
        return replacing ? do_exit(ret) : ret;
    }
    set_proc_name(current, proc_name);
    return 0;
}


//lab5 function3 2411333
static void
copy_thread(struct proc_struct *proc, uintptr_t stack, struct trapframe *tf)
{
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE) - 1;
    *proc->tf = *tf;
    proc->tf->gpr.a0 = 0;
    if (stack != 0) proc->tf->gpr.sp = stack;
    else if (proc->tf->gpr.sp == 0) proc->tf->gpr.sp = (uintptr_t)proc->tf;
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)proc->tf;
}

int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    if (nr_process >= MAX_PROCESS) return -E_NO_FREE_PROC;
    struct proc_struct *proc = alloc_proc();
    if (proc == NULL) return -E_NO_MEM;    //失败直接返回
    proc->parent = current;
    assert(current->wait_state == 0);
    int ret = setup_kstack(proc);
    if (ret != 0) goto bad_proc;         //失败后跳到bad_proc释放PCB
    ret = copy_mm(clone_flags, proc);
    if (ret != 0) goto bad_kstack;       //失败后跳到bad_kstack释放内核栈，再释放PCB
    copy_thread(proc, stack, tf);
    bool intr_flag;
    local_intr_save(intr_flag);
    proc->pid = get_pid();   //申请PID
    hash_proc(proc);
    set_links(proc); // 挂入父进程的子链，set_links 内部已经递增 nr_process
    local_intr_restore(intr_flag);
    wakeup_proc(proc);
    return proc->pid;
bad_kstack:
    put_kstack(proc);
bad_proc:
    kfree(proc);
    return ret;
}


//lab5 function4 2410690
int
do_exit(int error_code)
{
    if (current == idleproc || current == initproc)
    {
        panic("idleproc or initproc cannot exit");
    }

    bool intr_flag;
    local_intr_save(intr_flag);

    struct mm_struct *mm = current->mm;
    if (mm != NULL)
    {
        current->pgdir = boot_pgdir_pa;
        lsatp(boot_pgdir_pa);
        flush_tlb();
        current->mm = NULL;
        if (mm_count_dec(mm) == 0)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
    }

    current->exit_code = error_code;
    current->state = PROC_ZOMBIE;

    struct proc_struct *parent = current->parent;
    if (parent != NULL && parent->wait_state == WT_CHILD)
    {
        wakeup_proc(parent);
    }

    while (current->cptr != NULL)
    {
        struct proc_struct *child = current->cptr;
        current->cptr = child->optr;
        if (current->cptr != NULL)
        {
            current->cptr->yptr = NULL;
        }

        child->parent = initproc;
        child->yptr = NULL;
        child->optr = initproc->cptr;
        if (child->optr != NULL)
        {
            child->optr->yptr = child;
        }
        initproc->cptr = child;
        if (child->state == PROC_ZOMBIE && initproc->wait_state == WT_CHILD)
        {
            wakeup_proc(initproc);
        }
    }

    local_intr_restore(intr_flag);
    schedule();
    panic("do_exit returned");
}

int
do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

int
do_kill(int pid)
{
    int ret = -E_INVAL;
    bool intr_flag;
    local_intr_save(intr_flag);
    struct proc_struct *proc = find_proc(pid);
    if (proc != NULL)
    {
        ret = -E_KILLED;
        if (!(proc->flags & PF_EXITING))
        {
            proc->flags |= PF_EXITING;
            if (proc->state == PROC_SLEEPING && (proc->wait_state & WT_INTERRUPTED))
            {
                wakeup_proc(proc);
            }
            ret = 0;
        }
    }
    local_intr_restore(intr_flag);
    return ret;
}

#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


//lab5 function2 2413497

static int
kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    // 内核线程在预留的陷阱帧下方运行。陷阱返回代码会将帧上方的地址
    // 作为下一次从用户态进入内核时的内核栈顶。
    struct trapframe *tf = (struct trapframe *)(current->kstack + KSTACKSIZE) - 1;
    memset(tf, 0, sizeof(*tf));
    tf->status = read_csr(sstatus);
    current->tf = tf;

    int ret = do_execve(name, strlen(name), binary, size);
    if (ret != 0)
    {
        return ret;
    }

    // __trapret 为下一次用户态陷阱设置 sscratch。保持中断关闭，直到
    // sret 完成返回用户态。
    intr_disable();
    forkrets(tf);
    panic("forkrets returned during kernel_execve");
}

static int
user_main(void *arg)
{
    (void)arg;
#if defined(LAB6_SCHED_BENCH)
    return KERNEL_EXECVE(schedbench);
#elif defined(TEST)
    return KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    return KERNEL_EXECVE(exit);
#endif
}

int
do_wait(int pid, int *code_store)
{
    if (pid < 0)
    {
        return -E_BAD_PROC;
    }

    for (;;)
    {
        // do_exit 和 do_kill 使用同样的关中断保护。将子进程检查和进入
        // WT_CHILD 等待状态放在同一临界区，避免错过退出唤醒。
        bool intr_flag;
        local_intr_save(intr_flag);
        if (current->flags & PF_EXITING)
        {
            local_intr_restore(intr_flag);
            return do_exit(-E_KILLED);
        }

        struct proc_struct *child;
        if (pid > 0)
        {
            child = find_proc(pid);
            if (child == NULL || child->parent != current)
            {
                local_intr_restore(intr_flag);
                return -E_BAD_PROC;
            }
        }
        else
        {
            child = current->cptr;
            if (child == NULL)
            {
                local_intr_restore(intr_flag);
                return -E_BAD_PROC;
            }
            while (child != NULL && child->state != PROC_ZOMBIE)
            {
                child = child->optr;
            }
        }

        if (child == NULL || child->state != PROC_ZOMBIE)
        {
            current->state = PROC_SLEEPING;
            current->wait_state = WT_CHILD;
            schedule();
            local_intr_restore(intr_flag);
            continue;
        }

        // 退出码成功写回后才注销子进程。写回失败时保留子进程，调用者
        // 可换用合法地址再次等待。
        if (code_store != NULL && !copy_to_user(current->mm, code_store,
                                                &child->exit_code, sizeof(*code_store)))
        {
            local_intr_restore(intr_flag);
            return -E_INVAL;
        }
        unhash_proc(child);
        remove_links(child);
        local_intr_restore(intr_flag);
        put_kstack(child);
        kfree(child);
        return 0;
    }
}

static int
init_main(void *arg)
{
    (void)arg;
    // SLOB 保留的空闲块仍可复用，和 PMM 空闲页一起统计。
    size_t free_bytes_before = nr_free_pages() * PGSIZE + slob_free_bytes();
    size_t allocated_before = kallocated();

    int pid = kernel_thread(user_main, NULL, 0);
    if (pid <= 0)
    {
        panic("could not create user_main: %e", pid);
    }

    // do_exit 会将孤儿进程交给 init。等待所有后代都被回收后再核对资源计数。
    int ret;
    while ((ret = do_wait(0, NULL)) == 0)
    {
        schedule();
    }
    assert(ret == -E_BAD_PROC);
    cprintf("all user-mode processes have quit.\n");
    assert(initproc->cptr == NULL && nr_process == 2);
    sched_bench_dump();
    assert(nr_free_pages() * PGSIZE + slob_free_bytes() == free_bytes_before);
    assert(kallocated() == allocated_before);
    cprintf("init check memory pass.\n");

    for (;;)
    {
        schedule();
    }
}

//lab4 2413497
void
proc_init(void)
{
    const char idle_name[PROC_NAME_LEN + 1] = "idle";
    const char init_name[PROC_NAME_LEN + 1] = "init";

    list_init(&proc_list);
    for (int i = 0; i < HASH_LIST_SIZE; i++)
    {
        list_init(&hash_list[i]);
    }

    idleproc = alloc_proc();
    assert(idleproc != NULL);
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, idle_name);
    nr_process = 1;
    current = idleproc;

    int pid = kernel_thread(init_main, NULL, 0);
    assert(pid > 0);
    initproc = find_proc(pid);
    assert(initproc != NULL);
    set_proc_name(initproc, init_name);
}

void
proc_run(struct proc_struct *proc)
{
    if (proc != current)
    {
        bool intr_flag;
        local_intr_save(intr_flag);
        struct proc_struct *prev = current;
        current = proc;

        uintptr_t satp = ((uintptr_t)SATP_MODE_SV39 << 60)
                         | (proc->pgdir >> RISCV_PGSHIFT);
        write_csr(satp, satp);
        flush_tlb();
        switch_to(&prev->context, &proc->context);

        local_intr_restore(intr_flag);
    }
}

void
cpu_idle(void)
{
    while (1)
    {
        if (current->need_resched)
        {
            schedule();
        }
    }
}

// For lab6, set the process's priority (bigger value will get more CPU time)
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    if (priority == 0)
        current->lab6_priority = 1;
    else
        current->lab6_priority = priority;
}
