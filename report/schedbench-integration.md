# Lab 6 调度对照实验接入说明（2411333）

对照实验在基线 `44c627d` 上接入本地联调分支 `lab6-wzy-schedbench`。内核采集和策略选择在显式传入 `SCHED_BENCH_POLICY` 时启用。以下步骤用于 WSL 实测和留存证据。

## 1. 框架接入位置

| 文件 / 函数 | 接入行为 |
| --- | --- |
| `code/Makefile` | `SCHED_BENCH_POLICY` 接受 `rr`、`fifo` 或 `sjf`，为内核选择测试宏。测试目标 `run-nox-schedbench` 复用普通 `make qemu` 的 RISC-V `virt` 和 loader 参数。 |
| `default_sched.h` / `sched_init()` | 声明 FIFO 和 SJF 调度类，按测试参数选择策略，用实际调度类名初始化采样。普通构建默认仍用 RR。 |
| `sched_class_enqueue()` / `sched_class_dequeue()` | 分别在成功入队和选中出队后记录 `READY`、`RUN`。重复选中当前进程也会记录 `RUN`，闭合就绪区间。 |
| `schedule()` | 在现有关中断区间内，切换之前为退出的当前进程记录 `DONE`。 |
| `alloc_proc()` | 已有的整块 PCB 清零会将 `sjf_last_burst_ticks` 初始化为 0。 |
| `user_main()` / `init_main()` | 测试镜像启动 `schedbench`，在所有用户进程回收后集中输出事件，随后继续做原有内存检查。 |

事件钩子沿用框架已有的单核关中断保护。关闭测试宏时采样接口为空操作。测试镜像只跟踪 `schedbench` 创建的用户态工作进程。首次就绪由父子进程的 `mm` 识别，退出时用已记录的 PID 关联。事件缓冲区容量为 4096 条，超过容量会设置溢出标记，分析器会拒绝该日志。

## 2. 校准和运行

工作量集中在 `schedbench.c`：短、中、长各为每段 200 万、800 万、3200 万次计算；`staggered` 两个短任务计划在 30、80 ms 发起创建。先校准再采集：检查 RR 中 `long_first/long` 至少两次获选（配合长任务跨过 5 tick 检查），确认短、中、长的运行量在 tick 粒度可分辨、长任务退出时间可接受，且若要观察竞争，应在证据表看到多个工作进程同时就绪。`sys_gettime()` 在 `kern/syscall/syscall.c` 中返回 `ticks * 10`；此处用的是内核时钟口径，而不是宿主墙钟。如果调整工作量或到达计划，保留原记录，之后用相同的新参数重跑全部三种策略。

先在 WSL 的 `code/` 目录跑一轮 RR 试测。

```bash
mkdir -p ../report/schedbench-logs
set -o pipefail
make clean && make SCHED_BENCH_POLICY=rr run-nox-schedbench \
    2>&1 | tee ../report/schedbench-logs/rr-pilot.log
python3 tools/analyze_schedbench.py --output-dir /tmp/lab6-rr-pilot \
    ../report/schedbench-logs/rr-pilot.log
```

确认启动日志为 `RR_scheduler`，等待 `SB_TRACE_END` 和 `init check memory pass.` 后按 `Ctrl-a` 再按 `x` 退出 QEMU。用分析器核对 9 个任务和 `long_first/long` 的获选次数。通过校准后再运行下方正式采集。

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

每轮开始时确认活动策略分别为 `RR_scheduler`、`FIFO_scheduler` 或 `SJF_scheduler`。待事件输出和内存检查结束后再退出 QEMU，每个文件保留一次冷启动。记录代码提交、工具链与 QEMU 版本、启动参数和 `MAX_TIME_SLICE`。正式实验使用九轮真实串口日志。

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
