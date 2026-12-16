#include <assert.h>
#include <default_sched.h>
#include <proc.h>

#define CFS_TICK_SCALE (1ULL << 20)

static void
cfs_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->min_vruntime = 0;
}

static struct proc_struct *
cfs_pick_next(struct run_queue *rq)
{
    struct proc_struct *next = NULL;
    list_entry_t *head = &rq->run_list;
    for (list_entry_t *entry = list_next(head); entry != head; entry = list_next(entry))
    {
        struct proc_struct *proc = le2proc(entry, run_link);
        if (next == NULL || proc->vruntime < next->vruntime)
        {
            next = proc;
        }
    }
    return next;
}

static void
cfs_update_min_vruntime(struct run_queue *rq, struct proc_struct *running)
{
    struct proc_struct *least = cfs_pick_next(rq);
    if (running != NULL && (least == NULL || running->vruntime < least->vruntime))
    {
        least = running;
    }
    if (least != NULL && least->vruntime > rq->min_vruntime)
    {
        rq->min_vruntime = least->vruntime;
    }
}

static void
cfs_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL);

    if (proc != current)
    {
        struct proc_struct *running = NULL;
        if (current != NULL && current != idleproc && current->state == PROC_RUNNABLE)
        {
            running = current;
        }
        cfs_update_min_vruntime(rq, running);
        if (proc->vruntime < rq->min_vruntime)
        {
            proc->vruntime = rq->min_vruntime;
        }
    }
    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)
    {
        proc->time_slice = rq->max_time_slice;
    }

    // Appending preserves enqueue order among equal vruntimes.
    list_add_before(&rq->run_list, &proc->run_link);
    rq->proc_num++;
    proc->rq = rq;
}

static void
cfs_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq && rq->proc_num > 0);
    list_del_init(&proc->run_link);
    rq->proc_num--;
    proc->rq = NULL;
}

static void
cfs_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    uint32_t weight = proc->lab6_priority == 0 ? 1 : proc->lab6_priority;
    uint64_t delta = CFS_TICK_SCALE / weight;
    if (delta == 0)
    {
        delta = 1;
    }

    const uint64_t max_vruntime = ~(uint64_t)0;
    proc->vruntime += delta > max_vruntime - proc->vruntime
                          ? max_vruntime - proc->vruntime : delta;
    cfs_update_min_vruntime(rq, proc);

    if (proc->time_slice > 0)
    {
        proc->time_slice--;
    }
    if (proc->time_slice <= 0)
    {
        proc->need_resched = 1;
    }
}

struct sched_class cfs_sched_class = {
    .name = "cfs_scheduler",
    .init = cfs_init,
    .enqueue = cfs_enqueue,
    .dequeue = cfs_dequeue,
    .pick_next = cfs_pick_next,
    .proc_tick = cfs_proc_tick,
};
