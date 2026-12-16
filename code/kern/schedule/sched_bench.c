#include <sched_bench.h>

#ifdef LAB6_SCHED_BENCH
#include <clock.h>
#include <proc.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sync.h>

#define SB_MAX_EVENTS 4096U
#define SB_MAX_JOBS 16U

enum event_kind { READY, RUN, DONE };

static const char *const kind_name[] = {"READY", "RUN", "DONE"};

static struct {
    unsigned int seq;
    enum event_kind kind;
    int pid;
    size_t tick;
    size_t estimate;
} events[SB_MAX_EVENTS];

static struct tracked_job {
    int pid;
    enum event_kind last;
} jobs[SB_MAX_JOBS];

static unsigned int event_count, job_count;
static int parent_pid;
static bool collecting, overflow, is_sjf;
static const char *policy_name, *trace_error;

static void
fail(const char *reason)
{
    if (trace_error == NULL) {
        trace_error = reason;
    }
}

/* The caller already holds the scheduler's interrupt guard. */
static void
append(enum event_kind kind, const struct proc_struct *proc)
{
    if (event_count == SB_MAX_EVENTS) {
        overflow = 1;
        return;
    }
    unsigned int i = event_count++;
    events[i].seq = i + 1;
    events[i].kind = kind;
    events[i].pid = proc->pid;
    events[i].tick = ticks;
    if (kind == RUN && is_sjf) {
        size_t estimate = proc->sjf_last_burst_ticks;
        events[i].estimate = estimate == 0 ? MAX_TIME_SLICE : estimate;
    }
}

static struct tracked_job *
lookup(int pid)
{
    for (unsigned int i = 0; i < job_count; i++) {
        if (jobs[i].pid == pid) {
            return &jobs[i];
        }
    }
    return NULL;
}

void
sched_bench_init(const char *policy)
{
    policy_name = policy;
    is_sjf = strcmp(policy, "SJF_scheduler") == 0;
    trace_error = NULL;
    event_count = job_count = 0;
    parent_pid = 0;
    overflow = 0;
    collecting = 1;
}

void
sched_bench_ready(const struct proc_struct *proc)
{
    if (!collecting || proc == idleproc) {
        return;
    }
    struct tracked_job *job = lookup(proc->pid);
    if (job != NULL) {
        if (job->last != RUN) {
            fail(job->last == DONE ? "pid_reuse" : "duplicate_ready");
            return;
        }
    } else {
        /* For the dedicated schedbench image only, not a generic user filter. */
        if (proc->mm == NULL || proc->parent == NULL || proc->parent->mm == NULL) {
            return;
        }
        if (parent_pid == 0) {
            parent_pid = proc->parent->pid;
        }
        if (proc->parent->pid != parent_pid || proc->pid == parent_pid) {
            fail("unexpected_parent");
            return;
        }
        if (job_count == SB_MAX_JOBS) {
            fail("too_many_jobs");
            return;
        }
        job = &jobs[job_count++];
        job->pid = proc->pid;
    }
    job->last = READY;
    append(READY, proc);
}

void
sched_bench_run(const struct proc_struct *proc)
{
    if (!collecting) {
        return;
    }
    struct tracked_job *job = lookup(proc->pid);
    if (job != NULL) {
        if (job->last != READY) {
            fail("run_without_ready");
            return;
        }
        job->last = RUN;
        append(RUN, proc);
    }
}

void
sched_bench_done(const struct proc_struct *proc)
{
    if (!collecting) {
        return;
    }
    /* do_exit has already released mm; the PID remains valid here. */
    struct tracked_job *job = lookup(proc->pid);
    if (job != NULL) {
        if (job->last != RUN) {
            fail(job->last == DONE ? "duplicate_done" : "done_without_run");
            return;
        }
        job->last = DONE;
        append(DONE, proc);
    }
}

void
sched_bench_dump(void)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    if (!collecting) {
        local_intr_restore(intr_flag);
        return;
    }
    collecting = 0;
    local_intr_restore(intr_flag);

    if (job_count == 0) {
        fail("no_jobs");
    }
    for (unsigned int i = 0; i < job_count; i++) {
        if (jobs[i].last != DONE) {
            fail("unfinished_job");
        }
    }
    const char *error = trace_error == NULL ? "none" : trace_error;
    cprintf("SB_TRACE_BEGIN policy=%s events=%u overflow=%u error=%s parent=%d\n",
            policy_name, event_count, (unsigned int)overflow, error, parent_pid);
    for (unsigned int i = 0; i < event_count; i++) {
        if (is_sjf && events[i].kind == RUN) {
            cprintf("SB_EVT seq=%u kind=%s tick=%lu pid=%d estimate=%lu\n",
                    events[i].seq, kind_name[events[i].kind], (unsigned long)events[i].tick,
                    events[i].pid, (unsigned long)events[i].estimate);
        } else {
            cprintf("SB_EVT seq=%u kind=%s tick=%lu pid=%d\n", events[i].seq,
                    kind_name[events[i].kind], (unsigned long)events[i].tick, events[i].pid);
        }
    }
    cprintf("SB_TRACE_END policy=%s events=%u overflow=%u error=%s parent=%d\n",
            policy_name, event_count, (unsigned int)overflow, error, parent_pid);
}
#endif /* LAB6_SCHED_BENCH */
