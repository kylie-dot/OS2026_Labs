#ifndef __KERN_SCHEDULE_SCHED_BENCH_H__
#define __KERN_SCHEDULE_SCHED_BENCH_H__

struct proc_struct;

#ifdef LAB6_SCHED_BENCH
void sched_bench_init(const char *policy);
void sched_bench_ready(const struct proc_struct *proc);
void sched_bench_run(const struct proc_struct *proc);
void sched_bench_done(const struct proc_struct *proc);
void sched_bench_dump(void);
#else
static inline void sched_bench_init(const char *policy) { (void)policy; }
static inline void sched_bench_ready(const struct proc_struct *proc) { (void)proc; }
static inline void sched_bench_run(const struct proc_struct *proc) { (void)proc; }
static inline void sched_bench_done(const struct proc_struct *proc) { (void)proc; }
static inline void sched_bench_dump(void) { }
#endif

#endif /* !__KERN_SCHEDULE_SCHED_BENCH_H__ */
