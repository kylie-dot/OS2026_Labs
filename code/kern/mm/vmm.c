#include <vmm.h>
#include <sync.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <error.h>
#include <pmm.h>
#include <riscv.h>
#include <kmalloc.h>

/*
  vmm design include two parts: mm_struct (mm) & vma_struct (vma)
  mm is the memory manager for the set of continuous virtual memory
  area which have the same PDT. vma is a continuous virtual memory area.
  There a linear link list for vma & a redblack link list for vma in mm.
---------------
  mm related functions:
   golbal functions
     struct mm_struct * mm_create(void)
     void mm_destroy(struct mm_struct *mm)
     int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
--------------
  vma related functions:
   global functions
     struct vma_struct * vma_create (uintptr_t vm_start, uintptr_t vm_end,...)
     void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
     struct vma_struct * find_vma(struct mm_struct *mm, uintptr_t addr)
   local functions
     inline void check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
---------------
   check correctness functions
     void check_vmm(void);
     void check_vma_struct(void);
     void check_pgfault(void);
*/

static void check_vmm(void);
static void check_vma_struct(void);
#ifdef TEST_DIRTY_COW
static void check_dirty_cow(void);
#endif

// mm_create -  alloc a mm_struct & initialize it.
struct mm_struct *
mm_create(void)
{
    struct mm_struct *mm = kmalloc(sizeof(struct mm_struct));

    if (mm != NULL)
    {
        list_init(&(mm->mmap_list));
        mm->mmap_cache = NULL;
        mm->pgdir = NULL;
        mm->map_count = 0;

        mm->sm_priv = NULL;

        set_mm_count(mm, 0);
        lock_init(&(mm->mm_lock));
    }
    return mm;
}

// vma_create - alloc a vma_struct & initialize it. (addr range: vm_start~vm_end)
struct vma_struct *
vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags)
{
    struct vma_struct *vma = kmalloc(sizeof(struct vma_struct));

    if (vma != NULL)
    {
        vma->vm_start = vm_start;
        vma->vm_end = vm_end;
        vma->vm_flags = vm_flags;
    }
    return vma;
}

// find_vma - find a vma  (vma->vm_start <= addr <= vma_vm_end)
struct vma_struct *
find_vma(struct mm_struct *mm, uintptr_t addr)
{
    struct vma_struct *vma = NULL;
    if (mm != NULL)
    {
        vma = mm->mmap_cache;
        if (!(vma != NULL && vma->vm_start <= addr && vma->vm_end > addr))
        {
            bool found = 0;
            list_entry_t *list = &(mm->mmap_list), *le = list;
            while ((le = list_next(le)) != list)
            {
                vma = le2vma(le, list_link);
                if (vma->vm_start <= addr && addr < vma->vm_end)
                {
                    found = 1;
                    break;
                }
            }
            if (!found)
            {
                vma = NULL;
            }
        }
        if (vma != NULL)
        {
            mm->mmap_cache = vma;
        }
    }
    return vma;
}

// check_vma_overlap - check if vma1 overlaps vma2 ?
static inline void
check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
{
    assert(prev->vm_start < prev->vm_end);
    assert(prev->vm_end <= next->vm_start);
    assert(next->vm_start < next->vm_end);
}

// insert_vma_struct -insert vma in mm's list link
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
{
    assert(vma->vm_start < vma->vm_end);
    list_entry_t *list = &(mm->mmap_list);
    list_entry_t *le_prev = list, *le_next;

    list_entry_t *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *mmap_prev = le2vma(le, list_link);
        if (mmap_prev->vm_start > vma->vm_start)
        {
            break;
        }
        le_prev = le;
    }

    le_next = list_next(le_prev);

    /* check overlap */
    if (le_prev != list)
    {
        check_vma_overlap(le2vma(le_prev, list_link), vma);
    }
    if (le_next != list)
    {
        check_vma_overlap(vma, le2vma(le_next, list_link));
    }

    vma->vm_mm = mm;
    list_add_after(le_prev, &(vma->list_link));

    mm->map_count++;
}

// mm_destroy - free mm and mm internal fields
void mm_destroy(struct mm_struct *mm)
{
    assert(mm_count(mm) == 0);

    list_entry_t *list = &(mm->mmap_list), *le;
    while ((le = list_next(list)) != list)
    {
        list_del(le);
        kfree(le2vma(le, list_link)); // kfree vma
    }
    kfree(mm); // kfree mm
    mm = NULL;
}

int mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
           struct vma_struct **vma_store)
{
    uintptr_t start = ROUNDDOWN(addr, PGSIZE), end = ROUNDUP(addr + len, PGSIZE);
    if (!USER_ACCESS(start, end))
    {
        return -E_INVAL;
    }

    assert(mm != NULL);

    int ret = -E_INVAL;

    struct vma_struct *vma;
    if ((vma = find_vma(mm, start)) != NULL && end > vma->vm_start)
    {
        goto out;
    }
    ret = -E_NO_MEM;

    if ((vma = vma_create(start, end, vm_flags)) == NULL)
    {
        goto out;
    }
    insert_vma_struct(mm, vma);
    if (vma_store != NULL)
    {
        *vma_store = vma;
    }
    ret = 0;

out:
    return ret;
}

//lab5 function3 2411333
int dup_mmap(struct mm_struct *to, struct mm_struct *from)
{
    assert(to != NULL && from != NULL);
    list_entry_t *list = &from->mmap_list;
    for (list_entry_t *le = list_next(list); le != list; le = list_next(le))  //遍历父进程，按VMA区间调用copy_range
    {
        struct vma_struct *vma = le2vma(le, list_link);
        struct vma_struct *nvma = vma_create(vma->vm_start, vma->vm_end, vma->vm_flags);
        if (nvma == NULL) return -E_NO_MEM;
        insert_vma_struct(to, nvma);   //挂入子进程链表
        bool share = 1;
        int ret = copy_range(to->pgdir, from->pgdir, vma->vm_start, vma->vm_end, share);
        if (ret != 0) return ret;
    }
    return 0;
}

int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
{
    if (mm == NULL || error_code != CAUSE_STORE_PAGE_FAULT) return -E_INVAL;   //必须是写时缺页异常
    uintptr_t la = ROUNDDOWN(addr, PGSIZE);
    if (!USER_ACCESS(la, la + PGSIZE)) return -E_INVAL;   

    lock_mm(mm);
    int ret = -E_INVAL;
    struct vma_struct *vma = find_vma(mm, addr);
    if (vma == NULL || vma->vm_start > addr || !(vma->vm_flags & VM_WRITE))   //vma必须存在并且逻辑上可写VM_WRITE
        goto out;
    pte_t *ptep = get_pte(mm->pgdir, la, 0);
    if (ptep == NULL || !(*ptep & PTE_V) || (*ptep & PTE_W) || !(*ptep & PTE_COW))    //pte必须存在且有效，且必须有pte_cow
        goto out;

    struct Page *page = pte2page(*ptep);
    uint32_t perm = (uint32_t)((*ptep & PTE_USER) | PTE_W) & ~PTE_COW;
    if (page_ref(page) == 1)  //单页引用，直接改权限
    {
        ret = page_insert(mm->pgdir, page, la, perm);
        goto out;
    }
    struct Page *npage = alloc_page();  //多引用时，分配新页并拷贝
    if (npage == NULL)
    {
        ret = -E_NO_MEM;
        goto out;
    }
    memcpy(page2kva(npage), page2kva(page), PGSIZE);
    ret = page_insert(mm->pgdir, npage, la, perm);
    if (ret != 0) free_page(npage);
out:
    unlock_mm(mm);
    return ret;
}
void exit_mmap(struct mm_struct *mm)
{
    assert(mm != NULL && mm_count(mm) == 0);
    pde_t *pgdir = mm->pgdir;
    list_entry_t *list = &(mm->mmap_list), *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        unmap_range(pgdir, vma->vm_start, vma->vm_end);
    }
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        exit_range(pgdir, vma->vm_start, vma->vm_end);
    }
}

bool copy_from_user(struct mm_struct *mm, void *dst, const void *src, size_t len, bool writable)
{
    if (!user_mem_check(mm, (uintptr_t)src, len, writable))
    {
        return 0;
    }
    memcpy(dst, src, len);
    return 1;
}

bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len)
{
    if (!user_mem_check(mm, (uintptr_t)dst, len, 1))
    {
        return 0;
    }
    memcpy(dst, src, len);
    return 1;
}

// vmm_init - initialize virtual memory management
//          - now just call check_vmm to check correctness of vmm
void vmm_init(void)
{
    check_vmm();
}

// check_vmm - check correctness of vmm
static void
check_vmm(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    check_vma_struct();
    // check_pgfault();

#ifdef TEST_DIRTY_COW
    check_dirty_cow();
#endif
    cprintf("check_vmm() succeeded.\n");
}

#ifdef TEST_DIRTY_COW
static void
check_dirty_cow(void)
{
    size_t nr_free_pages_store = nr_free_pages();
    uintptr_t la = 0x1000000;
    struct mm_struct *test_mm[2][2];

    for (int group = 0; group < 2; group++)
    {
        for (int role = 0; role < 2; role++)
        {
            struct mm_struct *mm = mm_create();
            assert(mm != NULL);
            struct Page *root = alloc_page();
            assert(root != NULL);
            mm->pgdir = page2kva(root);
            memcpy(mm->pgdir, boot_pgdir_va, PGSIZE);
            test_mm[group][role] = mm;
        }
        struct mm_struct *parent_mm = test_mm[group][0];
        struct mm_struct *child_mm = test_mm[group][1];
        assert(mm_map(parent_mm, la, PGSIZE, VM_READ | VM_WRITE, NULL) == 0);
        struct Page *parent_page = pgdir_alloc_page(parent_mm->pgdir, la,
                                                   PTE_U | PTE_R | PTE_W);
        assert(parent_page != NULL);
        memcpy(page2kva(parent_page), "ORIGINAL_SECRET", sizeof("ORIGINAL_SECRET"));
        assert(dup_mmap(child_mm, parent_mm) == 0);

        pte_t *parent_ptep = get_pte(parent_mm->pgdir, la, 0);
        pte_t *child_ptep = get_pte(child_mm->pgdir, la, 0);
        assert(parent_ptep != NULL && child_ptep != NULL);
        assert((*parent_ptep & PTE_COW) && !(*parent_ptep & PTE_W));
        assert((*child_ptep & PTE_COW) && !(*child_ptep & PTE_W));
        struct Page *child_page = get_page(child_mm->pgdir, la, NULL);
        assert(child_page != NULL);
        assert(page2pa(parent_page) == page2pa(child_page));
        assert(page_ref(parent_page) == 2);

        const char *tag = group == 0 ? "[Dirty COW Demo]" : "[Dirty COW Fix ]";
        cprintf("%s before: va=%p parent_pa=%p ref=%d content=\"%s\" "
                "child_pa=%p ref=%d content=\"%s\"\n",
                tag, (void *)la, (void *)page2pa(parent_page), page_ref(parent_page),
                (char *)page2kva(parent_page), (void *)page2pa(child_page),
                page_ref(child_page), (char *)page2kva(child_page));

        assert(user_mem_check(child_mm, la, 16, 1));
        if (group == 0)
        {
            // Bypass the read-only COW PTE through the kernel direct mapping.
            child_page = get_page(child_mm->pgdir, la, NULL);
            assert(child_page != NULL);
            memcpy(page2kva(child_page), "DIRTY_COW_HACKED", sizeof("DIRTY_COW_HACKED"));
            parent_page = get_page(parent_mm->pgdir, la, NULL);
            assert(parent_page != NULL);
            assert(strcmp(page2kva(parent_page), "DIRTY_COW_HACKED") == 0);
            assert(page2pa(parent_page) == page2pa(child_page));
            assert(page_ref(parent_page) == 2 && page_ref(child_page) == 2);
            cprintf("%s bypass write polluted the parent page\n", tag);
        }
        else
        {
            // Resolve COW before writing through the kernel direct mapping.
            if (!(*child_ptep & PTE_W))
            {
                assert(do_pgfault(child_mm, CAUSE_STORE_PAGE_FAULT, la) == 0);
            }
            child_page = get_page(child_mm->pgdir, la, NULL);
            assert(child_page != NULL);
            memcpy(page2kva(child_page), "SAFE_CHILD_WRITE", sizeof("SAFE_CHILD_WRITE"));
            parent_page = get_page(parent_mm->pgdir, la, NULL);
            assert(parent_page != NULL);
            assert(strcmp(page2kva(parent_page), "ORIGINAL_SECRET") == 0);
            assert(strcmp(page2kva(child_page), "SAFE_CHILD_WRITE") == 0);
            assert(page2pa(parent_page) != page2pa(child_page));
            assert(page_ref(parent_page) == 1 && page_ref(child_page) == 1);
            cprintf("%s forced COW kept parent and child isolated\n", tag);
        }
        cprintf("%s after: va=%p parent_pa=%p ref=%d content=\"%s\" "
                "child_pa=%p ref=%d content=\"%s\"\n",
                tag, (void *)la, (void *)page2pa(parent_page), page_ref(parent_page),
                (char *)page2kva(parent_page), (void *)page2pa(child_page),
                page_ref(child_page), (char *)page2kva(child_page));
    }

    for (int group = 0; group < 2; group++)
    {
        for (int role = 0; role < 2; role++)
        {
            struct mm_struct *mm = test_mm[group][role];
            exit_mmap(mm);
            free_page(kva2page(mm->pgdir));
            mm_destroy(mm);
        }
    }
    assert(nr_free_pages() == nr_free_pages_store);
    cprintf("check_dirty_cow() succeeded!\n");
}
#endif

static void
check_vma_struct(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    struct mm_struct *mm = mm_create();
    assert(mm != NULL);

    int step1 = 10, step2 = step1 * 10;

    int i;
    for (i = step1; i >= 1; i--)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    for (i = step1 + 1; i <= step2; i++)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    list_entry_t *le = list_next(&(mm->mmap_list));

    for (i = 1; i <= step2; i++)
    {
        assert(le != &(mm->mmap_list));
        struct vma_struct *mmap = le2vma(le, list_link);
        assert(mmap->vm_start == i * 5 && mmap->vm_end == i * 5 + 2);
        le = list_next(le);
    }

    for (i = 5; i <= 5 * step2; i += 5)
    {
        struct vma_struct *vma1 = find_vma(mm, i);
        assert(vma1 != NULL);
        struct vma_struct *vma2 = find_vma(mm, i + 1);
        assert(vma2 != NULL);
        struct vma_struct *vma3 = find_vma(mm, i + 2);
        assert(vma3 == NULL);
        struct vma_struct *vma4 = find_vma(mm, i + 3);
        assert(vma4 == NULL);
        struct vma_struct *vma5 = find_vma(mm, i + 4);
        assert(vma5 == NULL);

        assert(vma1->vm_start == i && vma1->vm_end == i + 2);
        assert(vma2->vm_start == i && vma2->vm_end == i + 2);
    }

    for (i = 4; i >= 0; i--)
    {
        struct vma_struct *vma_below_5 = find_vma(mm, i);
        if (vma_below_5 != NULL)
        {
            cprintf("vma_below_5: i %x, start %x, end %x\n", i, vma_below_5->vm_start, vma_below_5->vm_end);
        }
        assert(vma_below_5 == NULL);
    }

    mm_destroy(mm);

    cprintf("check_vma_struct() succeeded!\n");
}
bool user_mem_check(struct mm_struct *mm, uintptr_t addr, size_t len, bool write)
{
    if (mm != NULL)
    {
        if (!USER_ACCESS(addr, addr + len))
        {
            return 0;
        }
        struct vma_struct *vma;
        uintptr_t start = addr, end = addr + len;
        while (start < end)
        {
            if ((vma = find_vma(mm, start)) == NULL || start < vma->vm_start)
            {
                return 0;
            }
            if (!(vma->vm_flags & ((write) ? VM_WRITE : VM_READ)))
            {
                return 0;
            }
            if (write && (vma->vm_flags & VM_STACK))
            {
                if (start < vma->vm_start + PGSIZE)
                { // check stack start & size
                    return 0;
                }
            }
            start = vma->vm_end;
        }
        return 1;
    }
    return KERN_ACCESS(addr, addr + len);
}