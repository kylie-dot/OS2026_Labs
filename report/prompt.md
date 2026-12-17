# Lab6 提示词汇总

## 功能模块一　调度器框架准备与代码更新

**负责人**　2413497-姚嘉乐

### 一、Spec（设计依据）

| 修改位置 | 调用条件 | 完成后应满足的条件 |
| --- | --- | --- |
| `alloc_proc()` | PCB 已分配，尚未对其他进程可见 | 队列指针为空，链表节点自环，斜堆节点独立，默认权重为 1。首次入队由唤醒路径完成。 |
| `interrupt_handler()` | 收到 S 态时钟中断 | 续订时钟事件，更新一次 `ticks`。存在当前进程时向调度框架传递一次节拍。 |
| `schedule()` | 当前进程主动让出、阻塞、退出，或返回用户态前需要重调度 | 在本地关中断期间完成队列操作。选中进程出队后才能运行，空队列选 idle，只有进程改变时才切换上下文。 |

### 二、最终提示词

下面三份提示词按实际使用顺序列出。前两份对应指导书的两个编程任务，第三份用于把迁移过来的 `schedule()` 接入运行队列。

#### 任务一　更新进程控制块初始化

```text
[PROMPT]

请完成 RISC-V uCore Lab6 功能模块一的任务一：更新进程控制块初始化。

在 code/kern/process/proc.c 中找到以下实验标记：

//lab6 function1-1 YOUR CODE update alloc_proc

将 YOUR CODE 替换为学号 2413497，并在已有 alloc_proc() 函数的基础上补充 Lab6 新增调度字段的初始化逻辑。

遵循最小改动原则，保留前序实验的初始化代码和实验标记，仅修改该函数及对应标记，不修改其他文件和函数。

[RELY]

可以使用以下已有的数据结构和接口：

- kern/process/proc.h 中的 struct proc_struct。
- kern/schedule/sched.h 中的 struct run_queue 和 struct sched_class。
- libs/list.h 中的 list_init()。
- libs/skew_heap.h 中的 skew_heap_init()。
- alloc_proc() 中已有的 kmalloc() 和 memset()。

当前项目已实现 RR、Stride、FIFO、SJF 和简化 CFS 调度算法，可以参考 kern/schedule/ 下对应的实现。

[GUARANTEE]

更新以下函数：

static struct proc_struct *alloc_proc(void);

保证新创建的进程具有确定、合法的初始调度状态，能够兼容现有调度算法，同时保持原有 PCB 初始化逻辑、函数签名及返回值语义不变。

[SPECIFICATION]

1. rq 初始化为 NULL，表示进程尚未加入任何运行队列。
2. run_link 使用 list_init() 初始化为独立的双向循环链表节点。
3. time_slice 初始化为 0，在首次入队时由具体调度算法分配时间片。
4. lab6_run_pool 使用 skew_heap_init() 初始化，保证斜堆节点的父子指针均为空。
5. lab6_stride 初始化为 0，表示尚未累计调度步长。
6. lab6_priority 初始化为 1，提供合法的默认优先级，避免计算步长时出现除零问题。
7. vruntime 初始化为 0，表示尚未累计 CFS 虚拟运行时间。
8. sjf_last_burst_ticks 初始化为 0，表示尚无历史 CPU 执行时间记录。

新增初始化逻辑应位于原有 memset() 之后、函数成功返回之前。对于初始值为零的标量字段，可以复用已有的 memset() 清零结果。不得提前将进程加入运行队列，不得修改全局调度状态。
```

#### 任务二　更新时钟中断处理

```text
[PROMPT]

请完成 RISC-V uCore Lab6 功能模块一的任务二：更新时钟中断处理。

在 code/kern/trap/trap.c 中找到以下实验标记：

//lab6 function1-2 YOUR CODE update interrupt_handler

将 YOUR CODE 替换为学号 2413497，并在已有 interrupt_handler() 函数的基础上更新时钟中断处理逻辑，使时钟节拍能够正确传递给统一调度框架。

遵循最小改动原则，仅修改该函数及对应实验标记，保留其他中断处理逻辑，不修改其他文件和函数。

[RELY]

可以使用以下已有的数据结构和接口：

- kern/trap/trap.h 中的 struct trapframe。
- libs/riscv.h 中的 IRQ_S_TIMER 和 REGBYTES。
- kern/driver/clock.h 中的 clock_set_next_event() 和 ticks。
- kern/process/proc.h 中的 current 和 struct proc_struct。
- kern/schedule/sched.h 中的 sched_class_proc_tick()。

当前调度框架已经实现 sched_class_proc_tick()，负责将时钟节拍分派给具体调度类，并处理空闲进程的特殊情况。

[GUARANTEE]

更新以下函数：

static void interrupt_handler(struct trapframe *tf);

保证时钟中断能够持续触发，正确维护系统时钟计数，并通过统一调度接口驱动当前调度算法的时间片管理及重新调度机制。

[SPECIFICATION]

1. 保留原有中断原因提取方式及 IRQ_S_TIMER 分支判断逻辑。
2. 每次发生时钟中断时，调用 clock_set_next_event() 设置下一次时钟事件，并将 ticks 递增一次。
3. 当 current != NULL 时，调用 sched_class_proc_tick(current)，将时钟节拍交给当前调度类处理。
4. 移除原有直接设置 current->need_resched = 1 的逻辑，由调度框架决定是否需要重新调度。
5. 保证时钟中断能够持续运行，避免原有 print_ticks() 在 DEBUG_GRADE 模式下触发 panic()，导致 Lab6 测试提前终止。保留 print_ticks() 函数本身。
6. 不在中断处理函数中直接修改时间片、实现具体调度算法或调用 schedule()，由现有 trap() 返回路径处理重新调度请求。
```

#### 调度框架适配　更新 schedule()

```text
[PROMPT]

请完成 RISC-V uCore Lab6 调度框架中 schedule() 函数的适配。

当前 code/kern/schedule/sched.c 中的 schedule() 仍为前序实验迁移的实现，通过遍历全局进程链表 proc_list 选择下一个可运行进程。

请将其更新为基于 Lab6 统一调度类接口的实现，使其能够支持不同调度算法的切换。

遵循最小改动原则，仅修改 schedule() 函数，保留原有实验标记，并添加 //lab6 2413497 标记，不修改其他文件和函数。

[RELY]

可以使用以下已有的数据结构和接口：

- kern/process/proc.h 中的 struct proc_struct、current、idleproc 和 PROC_RUNNABLE。
- kern/schedule/sched.h 中的 struct sched_class 和 struct run_queue。
- kern/schedule/sched.c 中已有的调度类封装接口：
  - sched_class_enqueue(proc)
  - sched_class_dequeue(proc)
  - sched_class_pick_next()
- kern/process/proc.c 中的 proc_run()。

当前 sched_class_enqueue() 已经包含对 idleproc 的过滤逻辑，具体调度算法负责维护运行队列、进程数量、时间片及调度相关状态。

[GUARANTEE]

更新以下函数：

void schedule(void);

保证调度过程通过统一调度类接口完成进程的入队、选择和出队，正确处理当前进程状态、空运行队列及上下文切换，同时保持调度框架与具体调度算法解耦。

[SPECIFICATION]

1. 使用 local_intr_save() 保存并关闭本地中断，保护整个调度过程。
2. 将 current->need_resched 清零，表示本次调度请求已得到处理。
3. 如果当前进程处于 PROC_RUNNABLE 状态，调用 sched_class_enqueue(current) 将其重新加入运行队列。阻塞和退出的进程不得重新入队。
4. 调用 sched_class_pick_next() 选择下一个可运行进程，不再遍历 proc_list。
5. 如果成功选中进程，调用 sched_class_dequeue(next) 将其从运行队列中移除，即使选中的进程仍为 current 也需要执行出队操作。
6. 如果运行队列为空，即选择结果为 NULL，则选择 idleproc 作为下一个运行进程。
7. 将选中进程的 runs 字段递增一次。
8. 仅当 next != current 时调用 proc_run(next) 执行进程切换。
9. 调度结束后使用 local_intr_restore() 恢复原有中断状态。
10. 不直接操作运行队列内部数据结构，不自行修改时间片、优先级或其他调度算法专属字段，不在 schedule() 中实现任何具体调度策略。
```

### 三、实现迭代过程

1. 对照 `RR_enqueue()` 的断言，确认清零后的 `run_link` 还需要用 `list_init()` 建立自环。对照 Stride 和 CFS 的权重计算，将新进程的默认优先级设为 1。
2. 对照 `priority.c` 的运行时长和 `print_ticks()` 的评分分支，移除中断路径中每 100 tick 调用它的逻辑，保留函数定义。
3. 前两项任务完成后，发现唤醒路径已经把进程放入运行队列，旧版 `schedule()` 却直接遍历 `proc_list`。因此第三次提示词补上选取与出队的先后关系，并明确重新选中当前进程时也要出队。

<a id="rr-spec"></a>

## 功能模块二及 Challenge 1　RR、FIFO、非抢占式 SJF 和对照实验

**负责人**　2411333-吴卓彦

### 一、Spec（设计依据）

**1. 输入与调用条件**

- 以 `OS2026_Labs` 的 `Lab6` 公共基线 `9216b87` 创建 `lab6-wzy`。三个调度类复用 `sched.h` 的 `struct sched_class`。`run_link`、`rq` 和 `proc_num` 共同表示进程在队列中的归属与计数。框架调用 `pick_next()` 选择进程，再调用 `dequeue()` 取出选中项。
- RR 官方用例将全零队列交给 `init()`，模拟 PCB 只初始化了链表节点等测试所需字段。Spec 因此要求 `init()` 补默认时间片，并让进程状态的筛选留在通用框架。
- SJF 使用内核 `ticks` 测量运行段。上一段运行的结束点是框架进入下一次选择时，此时 `current` 仍指向上一进程。`alloc_proc()` 需将新增的 `sjf_last_burst_ticks` 置零。

**2. 输出与处理过程**

- RR 在 `default_sched.c` 实现初始化、出入队、选取及 tick 五个回调，导出 `default_sched_class`。队列空时返回 `NULL`。出入队维护节点、所属队列和计数。每个 tick 扣减剩余时间片，到 0 触发重调度，重新入队时补给耗尽的时间片。
- FIFO 从队首选取，SJF 从链表顺序取最短估计。初次估计为 5 tick，同估计按入队顺序。两种策略的 tick 回调均保留现有状态，进程在阻塞、退出或主动让出时交回 CPU。
- 三组负载用固定迭代次数定义工作量。采集内核 `READY`、`RUN`、`DONE`，校验任务退出值和事件完整性，再计算响应、周转和累计就绪等待。分批场景同时记录计划和实际释放情况。

**3. 修改范围与验收**

- RR 限于 `default_sched.c`。FIFO/SJF 新增独立策略文件，并在 `proc.h` 追加一个运行段估计字段。实验程序、采集模块、分析工具和接入说明作为独立文件交付，公共框架由负责该模块的成员统一接入。
- 审查 RR 队列和时间片边界，核对 FIFO 顺序以及 SJF 的历史估计和并列规则。用构造日志确认统计公式及错误检测。最后由实验者在 WSL 跑 `make grade` 与实际负载，并将日志及截图留作验收材料。

### 二、最终提示词

以下保留实际交给 AI 的三份四段式提示词。

#### RR 时间片轮转

```text
# Lab 6 Round Robin 调度器实现提示词

## [PROMPT]

在 `E:\大三上\OS\OS2026_Labs` 的个人分支 `lab6-wzy` 中完成 ucore/RISC-V Lab 6 功能模块二的 Round Robin 调度器。阅读下面列出的框架接口后，直接编辑 `code/kern/schedule/default_sched.c`，在 `//lab6 function2 YOUR CODE` 处实现功能。保留 `lab6 function2` 注释，将其中的 `YOUR CODE` 替换为学号 `2411333`。

## [RELY]

- `code/kern/schedule/sched.h` 定义 `struct sched_class`、`struct run_queue` 和 `MAX_TIME_SLICE`。队列的 RR 字段为 `run_list`、`proc_num` 和 `max_time_slice`。默认时间片为 5 个 tick。
- `code/kern/process/proc.h` 提供 `run_link`、`rq`、`time_slice`、`need_resched` 和 `le2proc`。新进程交给调度类入队前，调用方将 `run_link` 初始化为自环，并将 `rq` 设为 `NULL`。
- `code/libs/list.h` 提供 `list_init`、`list_add_before`、`list_del_init`、`list_empty` 和 `list_next`。
- `code/kern/schedule/default_sched.h` 已声明 `extern struct sched_class default_sched_class`。`sched.c` 负责调度切换、保护队列操作，以及 idle 的入队过滤和 tick 处理。框架调用 `pick_next` 取得候选进程，随后单独调用 `dequeue`。
- `code/tools/test_lab6.c` 的 `test_lab6_rr_scheduler()` 直接调用该类的五个回调。它从全零的 `struct run_queue` 开始测试，并使用初始化了 `run_link` 的模拟 PCB。模拟 PCB 的进程状态没有设为 `PROC_RUNNABLE`，进程状态筛选由通用框架负责。

## [GUARANTEE]

- 源码改动限于 `code/kern/schedule/default_sched.c`。沿用现有结构体、接口和链表工具。当前公共基线已合入 Stride 和 CFS，那些策略及公共框架由各自的模块负责。
- `default_sched_class` 的 `.name` 必须是 `RR_scheduler`，五个回调均绑定到本文件的 `static` 实现。回调保持下述签名。
- 本次由 AI 写入源码并静态复核。WSL 编译、QEMU、`make grade` 和测试证据由学生亲自完成。交付时只报告实际修改的文件、实现的行为及学生需要检查的点。

## [SPECIFICATION]

| 回调 | 行为 |
| --- | --- |
| `static void RR_init(struct run_queue *rq)` | 初始化 `run_list` 的哨兵节点，`proc_num` 设为 0。若 `max_time_slice` 非正，则设为 `MAX_TIME_SLICE`。保留调用方给出的正数配置。 |
| `static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc)` | 要求进程已脱队。用断言阻止重复入队或把其他队列上的节点再次插入。加入 `run_list` 的尾部，将 `proc->rq` 设为当前队列并增加 `proc_num`。当剩余时间片非正或大于 `rq->max_time_slice` 时补为 `rq->max_time_slice`，保留仍在有效范围内的剩余时间片。 |
| `static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc)` | 确认进程属于该队列、节点已链接且计数大于 0。移除指定节点并恢复其自环，将 `proc->rq` 清为 `NULL`，将 `proc_num` 减 1。 |
| `static struct proc_struct *RR_pick_next(struct run_queue *rq)` | 空队列返回 `NULL`。队列非空时把队首的 `run_link` 转成进程指针后返回。选择操作保持链表、计数和时间片原样。 |
| `static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc)` | 每次 tick 对正的 `time_slice` 减 1，减到 0 或已经为 0 时设置 `need_resched`。剩余时间片大于 0 时保留已有的 `need_resched` 值。正在执行的进程已从队列取出，tick 处理不以 `proc->rq` 指向当前队列为前提。 |

### 验收用例

1. 初始化一个全零队列，确认 `proc_num == 0`、`max_time_slice == MAX_TIME_SLICE`，且 `pick_next()` 返回 `NULL`。
2. 依次入队三个已初始化的 PCB。只调用 `pick_next()` 时应始终得到同一个队首，且计数不变。每轮显式出队、耗尽时间片并重新入队后，选择顺序为第 1、2、3、1 个进程。
3. 验证 `time_slice` 为 0 或超出上限时在入队处补足，合法的剩余时间片保留。出队后节点恢复自环，`proc->rq == NULL`，同一进程可以再次入队。
4. 将当前进程剩余时间片设为 2 且 `need_resched == 0`。首个 tick 后剩余 1，标记仍为 0。下一个 tick 后剩余 0 且标记变为 1。继续 tick 时剩余时间片仍为 0。
5. 前序迁移与框架任务合并后，由学生在 `code/` 下运行 `make grade`，确认输出 `[Test RR Scheduler] PASS`。整机测试使用官方提供的评分文件。
```

<a id="challenge1-spec"></a>

#### Challenge 1 的 FIFO 与非抢占式 SJF

```text
# Lab 6 Challenge 1 的 FIFO 和 SJF 实现提示词

## [PROMPT]

在 `E:\大三上\OS\OS2026_Labs` 的个人分支 `lab6-wzy` 中实现 ucore/RISC-V Lab 6 Challenge 1 的 FIFO 调度器和非抢占式 SJF 调度器。阅读现有调度接口后，直接创建 `code/kern/schedule/default_sched_fifo_sjf.c`，并在 `code/kern/process/proc.h` 的 `struct proc_struct` 中追加下文指定的 SJF 字段。交付两个可供通用调度框架选择的 `struct sched_class` 实例。

## [RELY]

- `code/kern/schedule/sched.h` 定义 `struct sched_class`、`struct run_queue` 和 `MAX_TIME_SLICE`。两个新调度类各提供 `init`、`enqueue`、`dequeue`、`pick_next`、`proc_tick` 五个回调。本实验每次启动选择一种策略，运行在单核上，使用一个全局运行队列。
- `code/kern/process/proc.h` 提供 `current`、`idleproc`、`struct proc_struct` 和 `le2proc`。队列使用 `run_queue.run_list`、`run_queue.proc_num` 以及进程的 `run_link` 和 `rq`。`code/libs/list.h` 提供现有的链表操作。
- `code/kern/schedule/sched.c` 的包装函数负责排除 idle，唤醒的非当前进程由框架入队。正式的 `schedule()` 需要先把仍可运行的当前进程入队，再调用 `pick_next` 并在有结果时对选中进程调用 `dequeue`，最后才切换 `current`。阻塞或退出的当前进程不重新入队。此分支的前序迁移与新版 `schedule()` 由其他成员交付。
- `code/kern/driver/clock.h` 提供 `extern volatile size_t ticks`。SJF 以调度边界间经过的时钟 tick 数为上一次 CPU 运行时长。`code/Makefile` 已从 `kern/schedule/` 收集 `.c` 文件。

## [GUARANTEE]

- 新文件导出 `fifo_sched_class` 和 `sjf_sched_class`，`.name` 分别使用 `FIFO_scheduler` 和 `SJF_scheduler`。相同的就绪队列操作可在新文件内共用。
- `proc.h` 仅追加 `size_t sjf_last_burst_ticks`，记录该进程上一次运行时长。这个字段由负责进程初始化的成员在 `alloc_proc()` 中置为 0。独立验证使用零初始化的 PCB。正式的类声明和启动选择由框架维护者接入。
- 本次源码修改范围为上述两个文件。当前 `default_sched.c` 中的 RR 改动以及已有的 Stride、CFS、`sched.c`、`default_sched.h`、`proc.c`、Makefile 和评分文件由各自的任务处理。
- AI 直接修改指定文件并静态核对。编译、QEMU、评分和测试取证由学生亲自完成。最终只报告实际修改和需要学生检查或转交框架维护者的接入点。

## [SPECIFICATION]

### 共用队列规则

1. 初始化空链表并将进程计数置零。进程运行所需的时间片由 RR 独立处理。
2. 等待 CPU 的进程从队尾入队。入队前检查 `rq == NULL` 和链表节点处于自环，入队后同步 `proc->rq` 与 `rq->proc_num`。
3. 出队时检查进程所属队列、节点已链接和计数为正。移除指定节点、恢复自环、清空其 `rq` 并递减队列计数。选择和移除按框架的两步调用执行。
4. 两种策略都采用非抢占式调度，`proc_tick` 保持时间片和 `need_resched` 原值。框架仍负责进程阻塞、退出、主动让出及 idle 的调度。

### FIFO

FIFO 每次选择队首，空队列返回 `NULL`。阻塞进程唤醒后重新从队尾排队。进程主动让出但仍可运行时，由框架把它放回队尾。后来到达的进程等待当前进程交出 CPU。

### 非抢占式 SJF

- 进程的估计值取 `sjf_last_burst_ticks`。字段为 0 时用 `MAX_TIME_SLICE` 作为初始估计，即 5 个 tick。选择时从队首扫描，优先返回估计值最小的进程。遇到相同估计值时保留先遇到的进程，即按入队顺序决定。
- 用策略内部的两个状态记录当前样本的起始 tick 和样本是否有效。SJF 初始化时把样本标为无效。框架对选中的非空闲进程调用 SJF 的 `dequeue` 后，它即将开始一次运行，记录此时的 `ticks` 并把样本标为有效。
- 下一次进入 SJF 的 `pick_next` 时，`current` 仍指向刚结束本轮运行的进程。如果存在有效样本且 `current` 是普通进程，将 `ticks - 起始 tick` 记入 `current->sjf_last_burst_ticks`，低于 1 tick 的运行按 1 记。随后清掉样本有效标记，再扫描队列。即使队列为空，这次采样也要结算。使用 `size_t` 的无符号差值计算经过的 tick。
- 先结算再比较，确保主动让出且已重新入队的当前进程立即使用新估计。样本区间从选中出队到下一次调度，进程在就绪队列中等待的时间不计入估计。`pick_next` 完成采样并返回候选项，链表和计数由 `dequeue` 更新。SJF 不根据新到进程的长度触发抢占。

### 个人验收与后续实测

1. 构造空队列和初始化过的 PCB，确认两个策略在空队列返回 `NULL`。依次入队甲、乙、丙，令 SJF 的已有估计分别为 3、1、2。按选中后出队的顺序检查 FIFO 返回甲、乙、丙，SJF 返回乙、丙、甲。再检查 SJF 的同估计值按入队顺序，以及新进程按 5 个 tick 参与比较。
2. 模拟一次 SJF 调度。进程选中出队时令 `ticks = 10`，运行后在 `ticks = 14` 进入下一次 `pick_next`，该进程仍是 `current`，这次估计应更新为 4。在调度前把它重新入队，并放入一个估计 5 的竞争者，验证本次比较立即使用更新值。另测队列为空仍提交样本，以及不足 1 tick 时按 1 记录。
3. 对两个类的 `proc_tick` 检查标记原值保持。补充检查计数、所属队列以及出队后链表节点自环。官方 `make grade` 可在基础模块合并后作为回归，FIFO 和 SJF 的调度顺序由上面的独立用例和后续整机实验检验。
4. 统一负载和数据采集将在下一阶段设计。实际对比时用相同的到达顺序和工作量，关注首次响应、完成时间及累计就绪等待。运行多个 CPU burst 的负载可以观察 SJF 从初始估计切换到实测估计后的选择。
```

#### Challenge 1 的完整对照实验

```text
# Lab 6 Challenge 1 完整对照实验实现提示词

## [PROMPT]

在 `E:\大三上\OS\OS2026_Labs` 的个人分支 `lab6-wzy` 中，为 ucore/RISC-V Lab 6 的 RR、FIFO 和非抢占式 SJF 实现可复现的对照实验。直接交付用户态工作负载、内核调度事件采集和日志分析工具，并写好公共框架的接入说明。学号为 `2411333`。

## [RELY]

- 三种调度类分别是 `default_sched_class`、`fifo_sched_class` 和 `sjf_sched_class`。现有实现位于 `code/kern/schedule/default_sched.c` 和 `code/kern/schedule/default_sched_fifo_sjf.c`。队列由 `sched.c` 的统一包装函数维护，选中进程经 `dequeue` 后才切换 `current`。SJF 在 `pick_next` 先结算上一段运行，再按实际估计值选择。首次用 `MAX_TIME_SLICE`，即 5 个 tick。
- `code/kern/driver/clock.h` 提供内核 `ticks`。`code/user/libs/ulib.h` 提供 `fork()`、`waitpid()`、`yield()`、`exit()`、`getpid()` 和 `gettime_msec()`。用户态没有可直接使用的定时睡眠接口。由父进程检查相对时间并主动让出 CPU 即可产生有限的分批负载。
- 根目录 `code/Makefile` 自动收集 `user/` 和 `kern/schedule/` 的 `.c` 文件，支持 `make run-nox-schedbench`。实际选用的调度类由 `sched_init()` 决定。`code/tools/grade.sh` 是现有基础评分入口。
- 当前公共基线 `9216b87` 已有 Stride 和 CFS，Lab 2–5 的前序迁移和新版 `schedule()` 仍待公共框架维护者合入。独立的负载、采集模块和分析工具可以先实现。

## [GUARANTEE]

- 创建 `code/user/schedbench.c`、`code/kern/schedule/sched_bench.c`、`code/kern/schedule/sched_bench.h`、`code/tools/analyze_schedbench.py` 和 `report/schedbench-integration.md`。这五个文件组成此次交付，说明文件内给出新增接口的实际签名、调用位置、构建配置及学生运行命令。
- `sched.c`、`default_sched.h`、`proc.c` 和 `Makefile` 的正式修改由公共框架维护者接入。保留正在开发的 RR、FIFO、SJF 代码和已有测试文件。所有调用点都要给出可按函数定位的最小改动，便于框架维护者落地。
- 测量使用相同的用户程序和同一组参数。测试模式的事件模块只有在 `LAB6_SCHED_BENCH` 启用时采集数据。关闭后基础评分仍走原有策略和入口。采集到容量上限或发现数据不完整时，应明确报错并让分析失败。
- AI 写入源码并做静态复核。学生亲自编译、跑 QEMU、执行 `make grade` 和生成实验截图。构造数据仅说明指标逻辑，实测表和图由真实串口日志生成。

## [SPECIFICATION]

### 1. 同一套用户负载

一个 `schedbench` 进程按固定顺序执行三个场景。每个场景先创建工作子进程，再回收它们。记录父进程 PID、场景名、稳定的任务标签、子进程 PID、每段固定迭代次数、段数、计划释放偏移和退出状态。每个子进程执行同一个有数据依赖的定长计算循环，将可复现的校验值放入 `exit()` 状态。用 32 位无符号算术确保循环语义确定，用 `volatile` 或等效方式保留实际循环工作。以固定迭代次数控制工作量，禁止用经过的墙钟时间结束 CPU 计算段，否则 RR 下的进程会在被抢占期间也消耗工作预算。

| 场景标识 | 固定负载 | 验收关注点 |
| --- | --- | --- |
| `mixed` | 近连续创建三名工作进程，顺序为中、短、长。每个任务至少两段等规模计算，段间调用一次 `yield()`。 | 能看到初始估计相同的选取，以及已经有历史样本的再次选取。计算量应合理，使短、中、长能在 tick 层面区分，并保留多个同时就绪的机会。 |
| `long_first` | 近连续创建一个长任务，再创建两个短任务。三者各做一段，计算期间不主动 `yield()`。 | 长任务的 CPU 工作覆盖多个 RR 时间片，观察短任务的首次响应，以及长任务获得 CPU 后 FIFO/SJF 的非抢占行为。 |
| `staggered` | 先创建一个长任务，再在限定的几个相对时间点各创建一个短任务。长任务含多段计算和段间 `yield()`。父进程用 `gettime_msec()` 的无符号差值判断到期，等待期间调用 `yield()`。 | 报告实际入队与计划释放的差异。实验可观察有限到达流下的延迟，不能据此断言出现了无限饥饿。 |

集中定义并输出工作量和释放参数。参考值由 AI 选定并写出校准步骤。学生首次运行检查长任务跨过 5 tick、长短可区分和退出耗时可接受。若调整参数，三种算法的正式实验统一重新运行。每个场景保留实际创建顺序和入队时刻。分批场景中控制进程也受当前策略调度，实际到达有偏差时必须在汇总中可见。

工作任务的计算段和父进程的释放循环内没有串口输出。父进程在场景全部回收后统一输出任务映射和状态，以免打印插入关键测量区间。检查每次 `fork()` 和 `waitpid()` 的返回值。发生错误时清理已经创建的子进程并发出明确的失败标记。成功结束前输出用例完成标记和预计任务总数。

### 2. 内核事件采集及接入契约

内核使用固定容量、线性追加的事件缓冲区，保存事件序号、事件种类、PID 和内核 `ticks`。只有 SJF 的 `RUN` 事件额外记录选择时的估计 tick，初值须展开为 5。热路径只写内存。最后一次性输出序列。单核调度的事件记录沿用原有中断保护，采样不改动运行队列、时间片、任务状态或原调度选择。

| 事件 | 约定的调用点 |
| --- | --- |
| `READY` | 通用 `sched_class_enqueue()` 成功调用活动策略的 `enqueue` 后。idle 过滤仍由已有外层处理。包含首次就绪及之后的唤醒和重新入队。 |
| `RUN` | 通用 `sched_class_dequeue()` 完成对选中任务的出队之后，实际 `proc_run()` 之前。即使选中的还是 `current`，也记录此事件以闭合等待区间。 |
| `DONE` | `schedule()` 进入已有的关中断区间后，若当前进程是 `PROC_ZOMBIE`，记录其离开 CPU 的时刻。此时 PCB 和 PID 仍有效。 |

测试镜像只运行 `schedbench` 作为首个用户程序。采集首次入队时，用真实的进程关系识别它创建的工作子进程。可以采用“子进程和父进程都有用户地址空间”的条件，已识别的子进程靠 PID 继续跟踪，尤其在退出已经清理 `mm` 时。排除控制父进程和内核线程的记录。用单独的父进程 PID 和任务映射做分析端复核。明确该办法只用于上述专用镜像。禁止复用已结束工作的 PID 记录，发现重复 PID 或重复结束时将该次实验标为无效。

缓冲区只在达到容量时设置失败标记，避免覆盖早期事件。输出头与尾包含实际策略、事件总数和溢出状态。保证终止输出后不再采样。接入说明须列出：

- 在 `default_sched.h` 宣告两个扩展类。在 `sched_init()` 内按测试构建的策略参数选择 RR、FIFO 或 SJF，正常构建保留当前分支原本的策略选择。建议 Makefile 仅在显式 `SCHED_BENCH_POLICY=rr|fifo|sjf` 时追加编译宏，并让未知策略参数报错。
- 在 `alloc_proc()` 初始化 `sjf_last_burst_ticks`。如果现有实现已对完整 PCB 清零，在接入说明中指出实际位置即可。
- 明确三个事件钩子的函数及前后顺序。所需初始化放在调度器启用前。输出放在 `init_main()` 完成用户进程回收之后，保持正常的内存检查。若实际 `init_main()` 结构不同，以用户程序和所有工作子进程都结束为条件定位。
- 在每次切换编译策略后先 `make clean`，避免增量构建复用旧策略。确认启动日志中的 `sched class` 与实验标签一致。

### 3. 日志协议与分析

采用稳定的空格分隔 `key=value` 单行协议。用户态提供 `SB_BEGIN`、`SB_JOB`、`SB_END`，内核提供 `SB_TRACE_BEGIN`、`SB_EVT`、`SB_TRACE_END`。如需补充字段，保留明确的字段文档。

| 记录 | 最少字段 |
| --- | --- |
| `SB_BEGIN` | 测试版本和控制父进程 PID。 |
| `SB_JOB` | `case`、`job`、`pid`、总迭代数、分段数、计划释放偏移、父进程观察到的实际释放偏移、`status`。 |
| `SB_END` | 成败和任务总数。 |
| `SB_TRACE_BEGIN` / `SB_TRACE_END` | 实际策略、事件数量、失败或溢出状态。 |
| `SB_EVT` | `seq`、`kind`、`tick`、`pid`，SJF 的 `RUN` 附带 `estimate`。 |

`analyze_schedbench.py` 使用 Python 标准库，接收多个串口日志，用 `--output-dir` 写出逐任务 CSV 和按策略、场景汇总的 CSV。以日志文件和其中实际策略区分试验轮次。遇到缺失起止标记、未知策略、损坏行、事件溢出、重复序号或任务、事件顺序不合法、未闭合的就绪区间、计划工作量不同或校验值不一致时给出具体日志和原因，并返回非零状态。忽略与实验无关的普通内核输出。对真实到达时刻偏差给出可见的标记，保留该试验数据和解释条件。

用事件序号处理同 tick 的先后。对每个工作 PID，把每个 `READY` 与紧随其后的 `RUN` 配对，再按下列要求输出数据。

- 首次响应 = 首次 `RUN` tick − 首次 `READY` tick。
- 周转 = `DONE` tick − 首次 `READY` tick。
- 累计就绪等待 = 所有 `RUN` 与对应 `READY` 的 tick 差之和。同 tick 的重新入队和再次选中贡献为 0。
- 同时输出真实到达的相对 tick、首次获选顺序、获选次数、结束 tick 和校验值。获选次数可以包含同一进程再次获选，不能直接当作上下文切换次数。
- 每种策略和每个场景汇总任务数、有效轮次数、三项指标的均值和最大值，保留按任务的明细。绘图可从 CSV 复现，重点展示三种策略在各场景的响应、周转和等待对照。
- 提供选取证据。在有多个工作进程同时就绪的 `RUN` 事件中，展示 FIFO/RR 的队首顺序，并对 SJF 展示首轮默认值、至少一次历史估计参与选择和同估计值的入队顺序。采集只覆盖工作子进程，结论适用于已观测的工作队列次序。证据不足时说明原因。

### 4. 验收与实验记录

1. 先用标明为构造数据的日志检验分析公式。任务在 tick 2 入队、5 获选、8 再入队、10 再获选、14 结束，期望响应 3、周转 12、累计等待 5 tick。再检查同 tick 事件、缺 `DONE` 和溢出日志。测试报告中的定量结果只使用真实日志。
2. 合入公共框架后，在 WSL 的 `code/` 下首先执行无测试参数的 `make grade`，核查 RR 和 Stride 的官方回归输出。随后对 RR、FIFO 和 SJF 分别构建并运行 `make SCHED_BENCH_POLICY=<策略> run-nox-schedbench`，使用实际接入的参数名。每种策略保留三次独立冷启动日志，共九轮。每轮需要有完成标记、完整事件及退出状态。
3. 校验各策略的场景参数和工作任务校验值一致，记录内核版本、代码提交、QEMU 环境和当前 `MAX_TIME_SLICE`。报告按场景解释差异，并说明初始估计、有限 tick 精度和分批任务实际释放偏差的影响。发现某场景没有出现预期竞争时保留原始结果，调整工作参数后重新跑完整三策略。
4. 交付时报告实际新增文件、接口签名和公共框架待接入项，说明学生如何生成逐任务表、汇总表和证据。源码或日志仍待实机验证时，用真实状态表述。
```

### 三、实现迭代过程

| 阶段                      | 实际现象                                                                                                                                | 处理与结果                                                                                                                            |
| ------------------------- | --------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------- |
| 第一轮　RR 源码预审及生成 | 官方 RR 测试直接用全零运行队列调用初始化，框架的选取和出队是两步。                                                                      | 将默认 5 tick、查看队首时保持队列原样、出队后节点恢复自环写入 Spec。AI 完成目标文件并保留学号标记，随后静态对照五个回调。             |
| 第二轮　WSL 评分与定位    | 测试注入后显示 `gmake build-priority failed`。失败现场有 `default_sched.o`，工作区仍缺 `interrupt_handler()` 和前序系统调用实现。 | 保留 RR 改动，区分 RR 对象文件已经生成与整机评分尚未执行到 RR 测试的状态。公共层补齐后重跑。                                          |
| 第三轮　FIFO/SJF 实现     | 首次运行没有历史样本。主动让出时当前进程可先入队，然后才完成新一轮选择。                                                                | 用 5 tick 冷启动，将上一运行段的结算放在 SJF 扫描之前。核对同估计值的队首优先、空队列也结算以及不足 1 tick 的处理。                   |
| 第四轮　采集与分析器验证  | 分批负载的实际到达受父进程何时运行影响，混用计划时刻会把释放偏差算入就绪等待。                                                          | 分别记录计划释放和真实入队时刻，按内核事件累计等待。构造数据算出 3、12、5 tick，缺结束事件、缓冲区溢出及 SJF 估计不符的输入均被拒绝。 |
| 第五轮　接入与整机验证 | 在 `44c627d` 基线上接入策略选择、采样和输出。RR 试测有 67 条事件，长任务获选 3 次。 | 正式运行 RR、FIFO、SJF 各 3 轮，9 份真实日志均通过校验，共 81 条任务记录。试测单独留存，正式结果见[实验报告第五节](report.md#lab6-schedbench-results)。 |


## 功能模块三：斜堆版 Stride 调度

**负责人：** 2410690-王睿瑜

### 一、Spec（设计依据）

**1. 输入与调用条件**

- 基于 `OS2026_Labs` 的 `lab6-wangruiyu` 分支，使用 `struct sched_class`、`struct run_queue` 和 PCB 已预留的 Stride 字段。
- 斜堆比较器接收两个 `lab6_run_pool` 节点，以 `le2proc()` 恢复所属 PCB。斜堆在比较结果等于 `-1` 时选前一个节点作为较小项。
- 调度框架应在同一关中断临界区内选中进程并立即出队，时钟中断经 `sched_class_proc_tick(current)` 传递节拍。

**2. 输出与处理过程**

- 实现初始化、入队、出队、选择与时钟五个回调，导出 `stride_sched_class`。队列操作同步维护堆根、`proc_num` 和 `proc->rq`。
- 按 32 位无符号差值比较 stride。选中最小项后增加步长 `max(1, BIG_STRIDE / priority)`，其中 `BIG_STRIDE = 2^31 - 1`，优先级 0 按 1 处理。
- 当前进程重新入队时保留累计值。新建或唤醒的进程对齐堆顶，堆空时以非 idle 当前进程的 stride 为基准，无此基准时从 0 开始。每次只将最小值推进至多半范围减一，使参与比较的真实跨度保持小于 `2^31`。

**3. 修改范围与验收**

- 只修改 `code/kern/schedule/default_sched_stride.c`，保留标记 `//lab6 function3 2410690`。
- 检查回绕、空队列、错误入出队和时间片耗尽；用单文件交叉编译和宿主测试验证。整机加权份额由联调后运行 `priority` 核对。

### 二、最终提示词

以下按本模板的四段式整理此前发给 Codex 的最终要求。

```text
[PROMPT]
在 ucore RISC-V Lab6 中实现功能模块三：斜堆版 Stride 调度器。
直接编辑 code/kern/schedule/default_sched_stride.c。

[RELY]
先用 git rev-parse --show-toplevel 和 git branch --show-current 确认
仓库是 /mnt/d/大三上/操作系统/Lab6/OS2026_Labs，分支是 lab6-wangruiyu。
阅读 sched.h、sched.c、default_sched.h、proc.h 和 skew_heap.h，
以实际的回调签名、节点字段和斜堆比较契约为准。

[GUARANTEE]
只编辑 default_sched_stride.c，保留 //lab6 function3 2410690。
路径或分支不符时报告实际结果。运行 git diff --check 并尝试单文件
RISC-V 交叉编译及宿主测试，记录实际命令、结果和联调阻塞。
不要提交或推送。

[SPECIFICATION]
1. 实现 proc_stride_comp_f、stride_init、stride_enqueue、
   stride_dequeue、stride_pick_next、stride_proc_tick，注册
   stride_sched_class 并绑定五个调度回调。
2. 入队和出队同步维护堆根、proc_num 和 proc->rq，并检查重复入队
   和错误出队。保留有效时间片，耗尽或超过上限时按 max_time_slice 设置。
3. 用 uint32_t 差值比较 stride，按斜堆约定返回 -1、0 或 1。
   验证 0xFFFFFFFE 排在 0x00000002 前面，同时验证反向和相等情况。
   说明如何保持实际跨度小于 2^31，处理新建或长期睡眠的进程入队。
4. 空堆返回 NULL。选中堆顶后按 BIG_STRIDE / priority 增加 stride，
   优先级为 0 时按 1，增量至少为 1。核对框架在同一关中断临界区
   内立即 dequeue(next) 的约定。
5. 每个 tick 扣减时间片，耗尽时设置 need_resched。框架就绪后
   在 QEMU 中运行 priority 验证 CPU 份额，报告实际运行结果。
```

### 三、实现迭代过程

| 阶段           | 实际现象                                                                        | 处理与结果                                                                                                               |
| -------------- | ------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------ |
| 接口核对       | 比较器返回值要符合斜堆的 `== -1` 判断，选中时更新键值会改变堆顶的原排序依据。 | 比较器明确返回 `-1`、`0` 或 `1`。由框架在同一临界区立即删除已选堆顶，删根只合并其子堆。                            |
| 编译与边界测试 | 需要核对回绕前后顺序、队列状态与连续调度结果。                                  | RISC-V 单文件交叉编译通过。回绕正向、反向、相等分别返回 `-1`、`1`、`0`，与 64 位参考模型对照的 50,000 次选择一致。 |
| 整机验证       | `make build-priority` 在 `trap.c` 缺少中断和异常处理函数处停止。            | 已取得宿主测试结果。待框架补齐后启用 Stride，运行 `priority` 并记录各进程的原始 `acc`。                              |

## Challenge 2：简化 CFS 调度

**负责人：** 2410690-王睿瑜

### 一、Spec（设计依据）

**1. 输入与调用条件**

- 复用同一调度类接口与就绪链表。调度框架将就绪进程加入队列，经 `pick_next()` 选择、`dequeue()` 取出，并把当前进程的时钟节拍交给 `proc_tick()`。
- PCB 保存独立的 64 位 `vruntime`，新进程由 `alloc_proc()` 初始化为 0。运行队列保存 `min_vruntime`。使用 `lab6_priority` 作为权重。

**2. 输出与处理过程**

- 入队追加到链表尾部，线性查找 `vruntime` 最小的就绪进程。相同时保留先入队者。
- 每个实际运行 tick 将 `vruntime` 增加 `max(1, 2^20 / weight)`，权重 0 按 1 处理，同时扣减时间片。就绪队列为空且只有一个运行进程时，队列基准仍可随该进程推进。
- 新建或唤醒进程入队时把 `vruntime` 抬到至少 `min_vruntime`。当前进程重新入队时保留累计值。

**3. 修改范围与验收**

- 新增 `default_sched_cfs.c`，在 `proc.h` 和 `sched.h` 增加调度字段，在 `default_sched.h` 导出调度类，在 `CMakeLists.txt` 登记源文件。Makefile 自动扫描调度目录。
- 验证同权重轮转、加权份额和长期睡眠后重新入队，同时运行 Stride 回归测试。真实阻塞唤醒需要已接通的内核阻塞路径。

### 二、最终提示词

以下按本模板的四段式整理此前发给 Codex 的最终要求。

```text
[PROMPT]
在 ucore RISC-V Lab6 中实现 Challenge 2：独立的简化 CFS 调度类。
直接编辑当前工作区源码，并保留已经实现的 Stride。

[RELY]
用 git rev-parse --show-toplevel、git branch --show-current 和
git status --short --branch 核对目标。
仓库是 /mnt/d/大三上/操作系统/Lab6/OS2026_Labs，分支是 lab6-wangruiyu。
先读取 sched.h、sched.c、default_sched.h、proc.h、proc.c 和 Makefile，
按实际接口检查进程字段的初始化和调度调用顺序。

[GUARANTEE]
调度类声明和必要字段沿用仓库组织方式，保留其他工作区改动与 sched_init
当前的默认选择。记录对象文件交叉编译、git diff --check 和宿主测试结果。
如整机验证受框架依赖阻塞，列出具体位置及接入要求。
不要提交或推送。

[SPECIFICATION]
1. 实现 cfs_sched_class 的五个回调。复用就绪链表，入队追加尾部，
   线性选择 vruntime 最小者，平局选先入队者。pick_next 只做选择，
   dequeue 交由框架调用。同步维护 run_link、proc_num 和 proc->rq。
2. 为每个进程保存独立的 64 位 vruntime。以 lab6_priority 为权重，
   0 按 1 处理。每 tick 按固定整数刻度除以权重更新 vruntime，
   增量至少为 1，同时扣减实际时间片并在耗尽时设置 need_resched。
3. 维护单调不减的 min_vruntime，并计入运行进程与就绪进程。
   覆盖仅有一个运行进程、就绪链表为空的情形。新建或唤醒的进程
   入队时将 vruntime 抬到至少 min_vruntime。当前进程重新入队时
   保留累计值。
4. 用实际回调做宿主测试，记录同权重执行次序、加权 tick 数，
   以及长期睡眠进程唤醒后首次获调度的时机。检查内核是否已有
   可用的阻塞唤醒路径，分别列出宿主实测与 QEMU 待联调的项目。
```

### 三、实现迭代过程

| 阶段               | 实际现象                                                                     | 处理与结果                                                                                                                                                               |
| ------------------ | ---------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| 记账与唤醒场景检查 | 长期睡眠测试需要覆盖只有 B 运行、就绪链表为空的阶段。                        | 运行进程每个 tick 参与基准更新。A 唤醒时 `vruntime` 从 2,097,152 抬到 10,487,857,152。B 再运行 3 ticks 后选中 A，A 用完保留的 3 ticks 后交回给 B。                     |
| 编译及公平性测试   | 需要核对新调度类能否独立编译，以及是否影响 Stride。                          | CFS 对象文件交叉编译、Stride 宿主回归均通过。同权重进程在 40 ticks 内各运行 20 ticks。权重为 1、2、3、4、5 的进程分别运行 10,000、20,000、30,000、40,000、50,000 ticks。 |
| 整机验证           | `make qemu` 在 `trap.c` 构建失败。当前骨架缺少可用于整机验证的阻塞路径。 | 补齐 PCB 初始化、`schedule()` 与时钟中断后验证加权份额；接通实际阻塞路径后，再测唤醒到首次获调度的 tick 数。                                                           |

### 统稿核对说明

测试数据来自宿主程序调用实际调度回调的结果。QEMU 的加权份额与内核实际阻塞唤醒结果待联调后补入。
