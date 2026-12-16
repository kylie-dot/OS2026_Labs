# Lab 6 调度对照实验接入说明（2411333）

本次新增 `code/user/schedbench.c`、`code/kern/schedule/sched_bench.{c,h}`、`code/tools/analyze_schedbench.py` 和本文。当前分支仍有 Lab 2–5 迁移占位；以下是供公共框架维护者落地的改动，不代表已接入或已运行。正常构建必须保持原有策略、用户程序选择和官方评分入口。

## 1. 公共框架最小接入

### `default_sched.h`、`Makefile` 和 `sched_init()`

在 `default_sched.h` 增加：

```c
extern struct sched_class fifo_sched_class;
extern struct sched_class sjf_sched_class;
```

`code/Makefile` 已自动收集 `user/` 和 `kern/schedule/`。以下分支放在 `KCFLAGS` 定义后、`$(call add_files_cc,...,kernel,...)` 前，只对内核生效。`build-%` 的递归 `make` 会继承命令行的 `SCHED_BENCH_POLICY`，不要覆盖传给 `build-%` 的 `DEFS`（它包含 `TEST/TESTSTART/TESTSIZE`）。

```make
ifneq ($(origin SCHED_BENCH_POLICY),undefined)
ifeq ($(SCHED_BENCH_POLICY),rr)
KCFLAGS += -DLAB6_SCHED_BENCH -DLAB6_SCHED_BENCH_RR
else ifeq ($(SCHED_BENCH_POLICY),fifo)
KCFLAGS += -DLAB6_SCHED_BENCH -DLAB6_SCHED_BENCH_FIFO
else ifeq ($(SCHED_BENCH_POLICY),sjf)
KCFLAGS += -DLAB6_SCHED_BENCH -DLAB6_SCHED_BENCH_SJF
else
$(error SCHED_BENCH_POLICY must be rr, fifo, or sjf)
endif
endif
```

在 `sched.c` 包含 `<sched_bench.h>`。在 `sched_init()` 确定 `sched_class` 的位置按下面选择；普通构建的 `else` 使用维护者合入后的原本选择。调用 `sched_bench_init(sched_class->name)`，确保在首次入队和计时调度开始之前完成；保留已有 `rq`、时间片及调度类初始化和 `sched class` 输出。

```c
#if defined(LAB6_SCHED_BENCH_RR)
    sched_class = &default_sched_class;
#elif defined(LAB6_SCHED_BENCH_FIFO)
    sched_class = &fifo_sched_class;
#elif defined(LAB6_SCHED_BENCH_SJF)
    sched_class = &sjf_sched_class;
#else
    sched_class = &default_sched_class; /* 保留普通构建原本的选择 */
#endif
    sched_bench_init(sched_class->name);
```

### 函数接口及调用顺序

```c
void sched_bench_init(const char *policy);
void sched_bench_ready(const struct proc_struct *proc);
void sched_bench_run(const struct proc_struct *proc);
void sched_bench_done(const struct proc_struct *proc);
void sched_bench_dump(void);
```

| 文件 / 函数 | 插入位置 |
| --- | --- |
| `sched.c` / `sched_class_enqueue(proc)` | 在现有 `proc != idleproc` 分支内，紧跟 `sched_class->enqueue(rq, proc)` 调用 `sched_bench_ready(proc)`。首次就绪和后续唤醒、重新入队统一走此处。 |
| `sched.c` / `sched_class_dequeue(proc)` | 在选中进程出队后紧跟 `sched_bench_run(proc)`。不要移到 `proc_run()` 或 `next != current` 分支内。若迁移后的框架还有非选中移除路径，不在这些路径记录 `RUN`。 |
| `sched.c` / `schedule()` | 进入已有的关中断区后，且进入入队、选取和切换前，若 `current != NULL && current->state == PROC_ZOMBIE`，调用 `sched_bench_done(current)`。此时即使 `mm` 已释放，PCB 和 PID 仍有效。仍可运行的 `current` 入队，然后 `pick_next`，再对非空候选 `dequeue`，最后才切换 `current`。 |
| `proc.c` / `alloc_proc()` | 追加 `proc->sjf_last_burst_ticks = 0;`，或确认恢复的 `alloc_proc()` 已对完整 `struct proc_struct` 清零。当前文件只有该函数的实验占位。 |
| `proc.c` / `init_main()` | 包含 `<sched_bench.h>`；在首个用户程序及其所有工作子进程均退出、回收之后，在现有内存/页数检查前的可安全打印位置调用 `sched_bench_dump()`。保留原有检查。专用镜像用 `KERNEL_EXECVE(schedbench)`（或确认现有 `KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE)` 实际启动 `schedbench`），不要同时启动其他用户负载。 |

事件钩子沿用框架原有的单核中断保护。初始化、事件和输出接口关闭宏后为空操作，不分配事件缓冲。开启时只追加，容量是 4096 条；第 4097 条触发 `overflow=1`，不覆盖已有数据。结束打印前先停止采样。采集只在**专用镜像**有效：首次入队时识别子进程与父进程都有 `mm` 的进程，锁定首个匹配的父 PID，随后按工作 PID 跟踪直到结束。不要在通用镜像使用此过滤规则；控制进程和内核线程不进入工作事件流。PID 记录在整轮实验内不回收，复用已结束 PID、重复结束或未完成跟踪都会使该轮无效。

迁移时另需确认：`do_fork()` 首次唤醒前已设置子进程的 `pid`、`parent` 和 `mm`；`do_wait()` 通过 `waitpid(pid, &status)` 返回完整的 `int exit_code`，不做 POSIX 式编码或截断；时钟中断继续递增 `ticks` 并调用原有策略 tick 路径。专用镜像请避免周期性调试打印（尤其是中断中的打印）插进 `SB_` 行；普通构建、评分输出和计时逻辑保持不变。

## 2. 校准和运行

工作量集中在 `schedbench.c`：短、中、长各为每段 200 万、800 万、3200 万次计算；`staggered` 两个短任务计划在 30、80 ms 发起创建。先校准再采集：检查 RR 中 `long_first/long` 至少两次获选（配合长任务跨过 5 tick 检查），确认短、中、长的运行量在 tick 粒度可分辨、长任务退出时间可接受，且若要观察竞争，应在证据表看到多个工作进程同时就绪。`sys_gettime()` 在 `kern/syscall/syscall.c` 中返回 `ticks * 10`；此处用的是内核时钟口径，而不是宿主墙钟。如果调整工作量或到达计划，保留原记录，之后用相同的新参数重跑全部三种策略。

在 WSL 的 `code/` 下运行（先确认没有在环境中导出 `SCHED_BENCH_POLICY`）：

```bash
unset SCHED_BENCH_POLICY
make clean
make grade

mkdir -p ../report/schedbench-logs
set -o pipefail
for policy in rr fifo sjf; do
    make clean || break
    for round in 1 2 3; do
        make SCHED_BENCH_POLICY="$policy" run-nox-schedbench \
            2>&1 | tee "../report/schedbench-logs/$policy-$round.log" || break 2
    done
done
```

每轮启动确认 `sched class` 分别为 `RR_scheduler`、`FIFO_scheduler` 或 `SJF_scheduler`。等 `SB_TRACE_END` 和框架正常检查输出后再退出可能仍留在 idle 的 QEMU（`-nographic` 默认 `Ctrl-a x`），每个文件只保留一次冷启动。基础评分检查 RR、Stride；不要把基准 CSV 当成官方评分。当前 `qemu` 目标使用 RISC-V `virt`/loader，而 `run-nox-%` 的模板使用 `QEMUOPTS` 中的磁盘参数。若合入后后者不能启动，维护者可仅对专用策略在 `run-nox-%` 的配方使用 `$(V)$(QEMU) -machine virt -nographic -bios default -device loader,file=$(UCOREIMG),addr=0x80200000`，保留 `build-%` 和普通构建的评分入口。不改 Makefile 时，可改用 `make SCHED_BENCH_POLICY=<策略> build-schedbench`，然后手工用相同的 `virt` 命令启动 `bin/ucore.img`，并保留串口日志。记录代码提交、内核/工具链与 QEMU 版本、启动参数和 `MAX_TIME_SLICE`。正式实验使用九轮真实串口日志。

## 3. 协议与 CSV

每条记录独占一行，空格分隔 `key=value`。不以 `SB_` 开头的普通启动/内核输出不参加分析。

| 记录 | 字段 |
| --- | --- |
| `SB_BEGIN` | `version=1 parent=<控制进程 PID>`。 |
| `SB_JOB` | `case job pid iters segment_iters segments plan_ms release_ms start_ms status`。`iters` 为总迭代数，`segment_iters` 为单段次数；`start_ms` 为场景起始用户时钟；`release_ms` 为父进程在 `fork` 前观察的相对时刻，不等同于 `READY`。`status` 为 32 位 LCG（初值 1）末值的低 30 位。 |
| `SB_FAIL` / `SB_END` | `SB_FAIL` 为错误详情 `case job op code`；`SB_END` 为 `ok jobs expected`，`jobs` 是已输出映射数，`expected` 为预计总数 9。 |
| `SB_TRACE_BEGIN` / `SB_TRACE_END` | `policy events overflow error parent`。两端须一致，`policy` 为真实调度类名称；正常为 `overflow=0 error=none`。 |
| `SB_EVT` | `seq kind tick pid`，序号从 1 连续递增。同 tick 按序号排序。仅 SJF 的 `RUN` 多 `estimate`（选择时的估计 tick，初值 5）。 |

```bash
python3 tools/analyze_schedbench.py --output-dir ../report/schedbench-csv \
    ../report/schedbench-logs/{rr,fifo,sjf}-{1,2,3}.log
```

- `tasks.csv`：逐任务，含创建顺序、到达 tick、相对场景起点的到达 tick、控制进程释放偏差及内核实际到达偏差、首次获选顺序、获选次数、结束 tick、校验值。响应为首次 `RUN − READY`；周转为 `DONE − 首次 READY`；就绪等待将每个 `READY → RUN` 的差相加。同 tick 差为 0；获选不等于切换。
- `summary.csv`：按策略和场景计任务数、有效轮次，统计三项指标的均值和最大值，也统计迟到任务。`arrival_delayed=1` 标识实际入队晚于计划；不丢弃这类结果。比较时同时检查 `controller_delay_ms`，区分控制进程获得 CPU 的迟滞与 `fork` 前采样到实际入队之间的差。
- `selection_evidence.csv`：列出所有有多个工作进程就绪的选取，按 `READY` 序号展示候选及实际获选者。SJF 的候选估计从首次 5 tick 或上一次 `RUN → READY` 推算，并用 `RUN estimate` 核对获选者。这里依赖工作任务不阻塞、`schedule()` 关中断且重入队后马上选取；不能用于任意阻塞进程。`matches=0` 表示与可见候选预期不符，应排查。控制进程及内核线程不可见，不把此表当作完整调度队列。
- `evidence_coverage.csv`：每轮每场景列出看到和没看到的证据。`initial_defaults` 表示多个首次运行任务按相同默认值竞争；`historical_estimate` 表示至少一个已有样本的任务参与比较；`tie_fifo` 表示最短估计同值时按入队顺序。没有多任务同时就绪或证据不足时，不从单轮推断策略差异。

绘图可以直接从 `summary.csv` 按场景和策略取响应、周转、等待的均值/最大值，并用 `tasks.csv` 核对离群任务。说明初始估计、tick 精度及计划/实际释放偏差。`staggered` 只有两个有限的后来任务，不足以证明无限饥饿。

## 4. 构造数据验收（不是实测）

正式协议要求完整九个任务。下方构造数据示例补齐其余八个任务，用每任务 1 次迭代的校验值 `1015568748`。勿与实测日志一同送入分析器。

```bash
python3 - <<'PY' > /tmp/schedbench-synthetic.log
print('SB_BEGIN version=1 parent=2')
roster = [('mixed', ['medium', 'short', 'long']),
          ('long_first', ['long', 'short1', 'short2']),
          ('staggered', ['long', 'short1', 'short2'])]
events = []
pid = 2
for case, jobs in roster:
    for job in jobs:
        pid += 1
        start = {'mixed': 0, 'long_first': 150, 'staggered': 200}[case]
        if pid == 3:
            schedule = [('READY', 2), ('RUN', 5), ('READY', 8), ('RUN', 10), ('DONE', 14)]
        else:
            tick = 15 + pid
            schedule = [('READY', tick), ('RUN', tick), ('DONE', tick)]
        release = schedule[0][1] * 10 - start
        print(f'SB_JOB case={case} job={job} pid={pid} iters=1 segment_iters=1 segments=1 '
              f'plan_ms=0 release_ms={release} start_ms={start} status=1015568748')
        events.extend((kind, tick, pid) for kind, tick in schedule)
print('SB_END ok=1 jobs=9 expected=9')
meta = f'policy=RR_scheduler events={len(events)} overflow=0 error=none parent=2'
print('SB_TRACE_BEGIN ' + meta)
for seq, (kind, tick, pid) in enumerate(events, 1):
    print(f'SB_EVT seq={seq} kind={kind} tick={tick} pid={pid}')
print('SB_TRACE_END ' + meta)
PY
python3 tools/analyze_schedbench.py --output-dir /tmp/schedbench-formula /tmp/schedbench-synthetic.log
```

首项预期为响应 `3`、周转 `12`、就绪等待 `5` tick；其余同 tick 任务的三项均为 `0`。负例：复制生成器，去掉首项 `('DONE', 14)`（其他序号/总数仍自动生成），预期报缺 `DONE`；或将 `meta` 中的 `overflow=0` 改为 `overflow=1`，预期报溢出并返回非零。实测表和图不要使用此构造数据。
