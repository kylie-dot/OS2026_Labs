#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 function3 2410690

#define STRIDE_HALF_RANGE 0x80000000U
#define BIG_STRIDE (STRIDE_HALF_RANGE - 1U)

static int
proc_stride_comp_f(void *a, void *b)
{
    struct proc_struct *pa = le2proc(a, lab6_run_pool);
    struct proc_struct *pb = le2proc(b, lab6_run_pool);
    uint32_t diff = pa->lab6_stride - pb->lab6_stride;

    if (diff == 0)
    {
        return 0;
    }
    return diff >= STRIDE_HALF_RANGE ? -1 : 1;
}

static void
stride_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->lab6_run_pool = NULL;
    rq->proc_num = 0;
}

static void
stride_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL);

    skew_heap_entry_t *root = rq->lab6_run_pool;
    if (proc != current)
    {
        // Start new and waking tasks at the queue minimum. If only the
        // current task is running, use its stride as the queue baseline.
        if (root != NULL)
        {
            proc->lab6_stride = le2proc(root, lab6_run_pool)->lab6_stride;
        }
        else
        {
            proc->lab6_stride = (current != NULL && current != idleproc)
                                    ? current->lab6_stride : 0;
        }
    }

    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)
    {
        proc->time_slice = rq->max_time_slice;
    }

    // Merge a singleton with the queue as the second operand so the
    // existing root wins ties.
    skew_heap_entry_t *entry = &proc->lab6_run_pool;
    skew_heap_init(entry);
    rq->lab6_run_pool = skew_heap_merge(entry, root, proc_stride_comp_f);
    rq->proc_num++;
    proc->rq = rq;
}

static void
stride_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq && rq->proc_num > 0 && rq->lab6_run_pool != NULL);

    skew_heap_entry_t *entry = &proc->lab6_run_pool;
    skew_heap_entry_t *parent = entry->parent;
    if (parent == NULL)
    {
        assert(entry == rq->lab6_run_pool);
    }
    else
    {
        assert(parent->left == entry || parent->right == entry);
    }

    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool, entry, proc_stride_comp_f);
    skew_heap_init(entry);
    rq->proc_num--;
    proc->rq = NULL;
}

static struct proc_struct *
stride_pick_next(struct run_queue *rq)
{
    if (rq->lab6_run_pool == NULL)
    {
        return NULL;
    }

    struct proc_struct *proc = le2proc(rq->lab6_run_pool, lab6_run_pool);
    uint32_t priority = proc->lab6_priority == 0 ? 1 : proc->lab6_priority;
    uint32_t step = BIG_STRIDE / priority;

    // Advancing the minimum by at most BIG_STRIDE keeps the span below
    // half the 32-bit range. The caller must remove this root immediately
    // in the same critical section, before any other heap operation.
    proc->lab6_stride += step == 0 ? 1 : step;
    return proc;
}

static void
stride_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc->time_slice > 0)
    {
        proc->time_slice--;
    }
    if (proc->time_slice <= 0)
    {
        proc->need_resched = 1;
    }
}

struct sched_class stride_sched_class = {
    .name = "stride_scheduler",
    .init = stride_init,
    .enqueue = stride_enqueue,
    .dequeue = stride_dequeue,
    .pick_next = stride_pick_next,
    .proc_tick = stride_proc_tick,
};
