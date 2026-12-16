#include <assert.h>
#include <clock.h>
#include <default_sched.h>
#include <list.h>
#include <proc.h>

static void nonpreemptive_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
}

static void nonpreemptive_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL);
    assert(list_empty(&proc->run_link) && list_prev(&proc->run_link) == &proc->run_link);

    list_add_before(&rq->run_list, &proc->run_link);
    proc->rq = rq;
    rq->proc_num++;
}

static void nonpreemptive_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq);
    assert(!list_empty(&proc->run_link));
    assert(rq->proc_num > 0);

    list_del_init(&proc->run_link);
    proc->rq = NULL;
    rq->proc_num--;
}

static void nonpreemptive_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    (void)rq;
    (void)proc;
}

static struct proc_struct *FIFO_pick_next(struct run_queue *rq)
{
    if (list_empty(&rq->run_list))
    {
        return NULL;
    }
    return le2proc(list_next(&rq->run_list), run_link);
}

/* One running sample for the single CPU and run queue. */
static size_t sjf_burst_start;
static bool sjf_sample_valid;

static void SJF_init(struct run_queue *rq)
{
    nonpreemptive_init(rq);
    sjf_sample_valid = 0;
}

static void SJF_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    nonpreemptive_dequeue(rq, proc);
    /* The selected process is about to run. */
    sjf_burst_start = ticks;
    sjf_sample_valid = 1;
}

static struct proc_struct *SJF_pick_next(struct run_queue *rq)
{
    /* current still names the outgoing process, which may already be queued. */
    if (sjf_sample_valid && current != NULL && current != idleproc)
    {
        size_t elapsed = ticks - sjf_burst_start;
        current->sjf_last_burst_ticks = elapsed == 0 ? 1 : elapsed;
    }
    sjf_sample_valid = 0;

    struct proc_struct *best = NULL;
    size_t best_estimate = 0;
    list_entry_t *head = &rq->run_list;
    for (list_entry_t *entry = list_next(head); entry != head; entry = list_next(entry))
    {
        struct proc_struct *proc = le2proc(entry, run_link);
        size_t estimate = proc->sjf_last_burst_ticks;
        if (estimate == 0)
        {
            estimate = MAX_TIME_SLICE;
        }
        if (best == NULL || estimate < best_estimate)
        {
            best = proc;
            best_estimate = estimate;
        }
    }
    return best;
}

struct sched_class fifo_sched_class = {
    .name = "FIFO_scheduler",
    .init = nonpreemptive_init,
    .enqueue = nonpreemptive_enqueue,
    .dequeue = nonpreemptive_dequeue,
    .pick_next = FIFO_pick_next,
    .proc_tick = nonpreemptive_proc_tick,
};

struct sched_class sjf_sched_class = {
    .name = "SJF_scheduler",
    .init = SJF_init,
    .enqueue = nonpreemptive_enqueue,
    .dequeue = SJF_dequeue,
    .pick_next = SJF_pick_next,
    .proc_tick = nonpreemptive_proc_tick,
};
