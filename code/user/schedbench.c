#include <stdio.h>
#include <ulib.h>

/* Lab 6 scheduler comparison, 2411333. Work sizes are per segment. */
#define SB_VERSION 1
#define SHORT_ITERS 2000000U
#define MEDIUM_ITERS 8000000U
#define LONG_ITERS 32000000U
#define JOBS_PER_CASE 3

struct job_spec {
    const char *name;
    uint32_t iters;
    unsigned int segments;
    unsigned int release_ms;
};

static const struct {
    const char *name;
    struct job_spec jobs[JOBS_PER_CASE];
} cases[] = {
    {"mixed", {{"medium", MEDIUM_ITERS, 2, 0}, {"short", SHORT_ITERS, 2, 0},
               {"long", LONG_ITERS, 2, 0}}},
    {"long_first", {{"long", LONG_ITERS, 1, 0}, {"short1", SHORT_ITERS, 1, 0},
                    {"short2", SHORT_ITERS, 1, 0}}},
    {"staggered", {{"long", LONG_ITERS, 3, 0}, {"short1", SHORT_ITERS, 1, 30},
                   {"short2", SHORT_ITERS, 1, 80}}},
};

static void
run_job(const struct job_spec *job)
{
    volatile uint32_t value = 1U;
    for (unsigned int segment = 0; segment < job->segments; segment++) {
        for (uint32_t i = 0; i < job->iters; i++) {
            value = value * 1664525U + 1013904223U;
        }
        if (segment + 1 < job->segments) {
            yield();
        }
    }
    exit((int)(value & 0x3fffffffU));
}

int
main(void)
{
    const unsigned int num_cases = sizeof(cases) / sizeof(cases[0]);
    const unsigned int expected = num_cases * JOBS_PER_CASE;
    unsigned int completed = 0;
    cprintf("SB_BEGIN version=%u parent=%d\n", (unsigned int)SB_VERSION, getpid());

    for (unsigned int c = 0; c < num_cases; c++) {
        int pids[JOBS_PER_CASE], statuses[JOBS_PER_CASE], wait_errors[JOBS_PER_CASE];
        unsigned int releases[JOBS_PER_CASE];
        unsigned int created = 0;
        int fork_error = 0;
        unsigned int start = gettime_msec();
        for (; created < JOBS_PER_CASE; created++) {
            const struct job_spec *job = &cases[c].jobs[created];
            unsigned int elapsed;
            while ((elapsed = gettime_msec() - start) < job->release_ms) {
                yield();
            }
            releases[created] = elapsed;
            int pid = fork();
            if (pid == 0) {
                run_job(job);
            }
            if (pid < 0) {
                fork_error = pid;
                break;
            }
            pids[created] = pid;
        }

        int wait_failed = 0;
        for (unsigned int j = 0; j < created; j++) {
            wait_errors[j] = waitpid(pids[j], &statuses[j]);
            if (wait_errors[j] != 0) {
                wait_failed = 1;
            }
        }
        if (wait_failed) {
            /* Drain any remaining children even if a PID-specific wait failed. */
            while (wait() == 0) {
            }
        }
        if (fork_error != 0 || wait_failed) {
            if (fork_error != 0) {
                cprintf("SB_FAIL case=%s job=%s op=fork code=%d\n",
                        cases[c].name, cases[c].jobs[created].name, fork_error);
            }
            for (unsigned int j = 0; j < created; j++) {
                if (wait_errors[j] != 0) {
                    cprintf("SB_FAIL case=%s job=%s op=waitpid code=%d\n",
                            cases[c].name, cases[c].jobs[j].name, wait_errors[j]);
                }
            }
            cprintf("SB_END ok=0 jobs=%u expected=%u\n", completed, expected);
            return 1;
        }
        for (unsigned int j = 0; j < created; j++) {
            const struct job_spec *job = &cases[c].jobs[j];
            cprintf("SB_JOB case=%s job=%s pid=%d iters=%u segment_iters=%u segments=%u"
                    " plan_ms=%u release_ms=%u start_ms=%u status=%d\n",
                    cases[c].name, job->name, pids[j], job->iters * job->segments,
                    job->iters, job->segments, job->release_ms, releases[j], start, statuses[j]);
            completed++;
        }
    }
    cprintf("SB_END ok=1 jobs=%u expected=%u\n", completed, expected);
    return 0;
}
