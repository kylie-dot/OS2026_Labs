# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
| --- | --- |
| **实验名称** | Lab 6　进程调度 |
| **小组成员** | 2413497-姚嘉乐、2411333-吴卓彦、2410690-王睿瑜 |
| **完成日期** | 2026-12-17 |

### 小组分工

| 成员 | 代码与实验任务 | 报告任务 |
| --- | --- | --- |
| 2413497-姚嘉乐（A） | 迁移 Lab2～Lab5，更新 PCB 初始化、时钟中断和 `schedule()`，完成基础模块的整机联调 | 实验整体逻辑、功能模块一及框架理解题、基础功能验证、实验总结和统稿 |
| 2411333-吴卓彦（B） | 实现 RR、FIFO 和非抢占式 SJF。编写 `schedbench` 对照负载、内核调度事件采集和日志分析工具，完成测试策略切换及采样钩子的框架接入。完成三种策略各三轮 QEMU 实测和接入后的 `make grade` 回归。 | 功能模块二、Challenge 1 的实现、对照实验设计与定量分析、对应提示词及测试证据 |
| 2410690-王睿瑜（C） | 实现斜堆版 Stride 和简化 CFS，验证回绕比较、加权调度及唤醒行为 | 功能模块三、Challenge 2 的实现与分析、对应提示词 |

---

## 一、实验目的

1. 理解从时钟中断到进程切换的过程，区分提出调度请求、选择进程和切换上下文的时机。
2. 掌握 uCore 调度类和运行队列的使用方法，在同一调度框架下实现 RR 和 Stride。
3. 用相同的用户程序观察等时间片轮转和按权重分配 CPU 的区别，结合进程等待与退出理解阻塞和唤醒。

---

## 二、实验环境

| 成员 | AI 编程工具 | 底层模型 |
| --- | --- | --- |
| 2413497-姚嘉乐 | VS Code | Codex 6.3Astra |
| 2411333-吴卓彦 | Claude Code（终端 Agent） | GPT-6.2Sol |
| 2410690-王睿瑜 | VS Code | Codex 6.2Sol |

---

## 三、实验整体逻辑分析

### 3.1 从等待子进程到分配 CPU 时间

在 Lab5 的 `exit` 程序中，父进程创建子进程后就调用 `waitpid()`。如果子进程还没有退出，父进程就要让出 CPU，等子进程退出后才能继续执行。Lab6 的 `priority` 程序则让五个子进程同时参与计算。当多个进程都处于就绪状态时，内核该先选谁，又该让它连续执行多久？

Lab5 的 `schedule()` 在全局进程链表中从当前位置向后查找，遇到第一个可运行进程就选中它。Lab6 把等待使用 CPU 的进程单独组织起来。进程被唤醒、主动让出 CPU 或用完时间片时，调度框架根据进程状态安排入队和出队，调度类决定选取顺序。这样，同一组子进程可以按队列顺序轮转，也可以按各自的权重分享 CPU。

### 3.2 功能的逐步实现

1. **恢复进程运行所需的前序功能。** 子进程要有独立的 PCB、内核栈和执行现场，父进程也要能等待并回收子进程。先把这些功能补齐，才能用用户程序观察调度结果。
2. **把进程接入调度框架。** 创建时初始化调度字段，就绪时入队。时钟中断把节拍交给调度类，时间片耗尽时设置 `need_resched`。从用户态陷入内核的进程在返回前检查这个标志。
3. **用统一接口实现不同的选取规则。** RR 从队首取进程，Stride 从斜堆取出累计值最小的进程。两者选出进程后，都由 `schedule()` 负责出队并决定是否调用 `proc_run()`。
4. **比较调度结果。** 保持 `priority` 的计算内容和优先级设置相同，分别用 RR、Stride 和简化 CFS 运行。再用 `exit` 和 `waitkill` 观察进程在等待、唤醒和退出时能否正常完成调度。

---

## 四、实验内容与实现

### 功能模块一　调度器框架准备、代码更新与理解

**负责人**　2413497-姚嘉乐

#### 模块功能描述

一个进程从创建到第一次运行，先由 `alloc_proc()` 准备调度字段，等 `do_fork()` 建好执行现场、分配 PID 并登记父子关系后，再由 `wakeup_proc()` 将它放进运行队列。进程获得 CPU 后，时钟中断负责把节拍交给调度类。执行 `schedule()` 时，框架根据进程当前的状态决定它能否再次参与选择。

#### 任务一　更新进程控制块初始化

##### 核心函数及实现思路

`code/kern/process/proc.c` 中的 `alloc_proc()` 已经用 `memset(proc, 0, sizeof(*proc))` 清零整个 PCB。因此 `time_slice`、`lab6_stride`、`vruntime` 和 `sjf_last_burst_ticks` 初值均为 0。在原有链表初始化之后，补充了以下四行。

```c
proc->rq = NULL;
list_init(&proc->run_link);
skew_heap_init(&proc->lab6_run_pool);
proc->lab6_priority = 1;
```

`list_link` 负责把进程挂到全局进程链表上，`run_link` 记录它在运行队列中的位置。例如，父进程调用 `waitpid()` 进入睡眠后，内核仍能在全局进程链表里找到它，调度器却要等它被唤醒后才能将它重新入队。这两个节点因此要分别初始化。

##### Spec 与提示词设计

我们从第一次入队的条件反推初值。RR 要求 `proc->rq == NULL`，且 `run_link` 的前驱和后继都指向节点自身。Stride 要求斜堆节点可以独立插入。新进程先使用权重 1，首次入队时再由具体算法分配时间片。

##### 最终提示词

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

##### 实现迭代过程
这里其实只要在函数里面增加一点初始化逻辑就可以了，实现非常简单，设计提示词后AI一次便成功完成任务，没有多次迭代。

#### 任务二　更新时钟中断处理

##### 核心函数及实现思路

在 `code/kern/trap/trap.c` 的 `interrupt_handler()` 中，保留中断原因的提取方式，将 S 态时钟中断分支更新为以下逻辑。

```c
if (cause == IRQ_S_TIMER)
{
    clock_set_next_event();
    ticks++;
    if (current != NULL)
    {
        sched_class_proc_tick(current);
    }
}
```

以 RR 为例，进程刚获得 5 tick 的完整时间片时，第一个节拍只把剩余时间片减到 4。若沿用 Lab5 每拍都设置 `need_resched` 的做法，进程在第一个节拍后就会重新参与调度。把节拍交给 `RR_proc_tick()` 后，进程可以连续用完这 5 个节拍，也可以在此之前主动让出 CPU。

##### Spec 与提示词设计

时钟事件的续订和系统计时需要持续进行，即使 `current` 为空也不能跳过。只有向调度类传递节拍时才需要判断 `current`。空闲进程的特殊处理已经包含在 `sched_class_proc_tick()` 中。

##### 最终提示词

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

##### 实现迭代过程

在使用评分脚本进行测试时发现，`make grade` 会定义 `DEBUG_GRADE`，原来的 `print_ticks()` 在这个条件下会调用 `panic()`。按 `sys_gettime()` 每 tick 折算 10 ms 的计时方式，第 100 个节拍只经过了 1000 ms，而 `priority` 要等到计时超过 2000 ms 才统计结果。因此保留了 `print_ticks()` 的定义，去掉了时钟中断中每 100 tick 调用它的分支。

#### 调度框架适配　更新 schedule()

##### 核心函数及实现思路

前两项完成后，`wakeup_proc()` 已经把新就绪的进程交给调度类，但从 Lab5 迁移来的 `schedule()` 仍然沿 `proc_list` 查找下一进程。如果直接运行找到的进程，它在运行队列里的节点就会一直保留。等它阻塞后再次被唤醒，RR 的入队断言便可能发现它已经属于某个队列。

为使进程的运行状态与队列中的记录一致，`code/kern/schedule/sched.c` 中的 `schedule()` 在关闭本地中断后按以下顺序操作。

```c
current->need_resched = 0;
if (current->state == PROC_RUNNABLE)
{
    sched_class_enqueue(current);
}

struct proc_struct *next = sched_class_pick_next();
if (next != NULL)
{
    sched_class_dequeue(next);
}
else
{
    next = idleproc;
}

next->runs++;
if (next != current)
{
    proc_run(next);
}
```

##### Spec 与提示词设计

这里要分别判断两个问题。当前进程还能否运行，决定它要不要重新入队。选出的进程是否就是当前进程，决定是否需要切换上下文。前一个判断在选取之前完成，后一个判断要等选中的进程出队后再做。

##### 最终提示词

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

##### 实现迭代过程

同样，没有经过多次迭代。

#### 任务三　理解调度器框架的实现

##### 1. 调度类结构体分析

`struct sched_class` 把一种调度算法需要提供的五个操作放在一起。`name` 用于启动时输出调度类名称，五个函数指针则分别指向该算法的具体实现。

| 函数指针 | 调用时机 | 调度类负责的工作 |
| --- | --- | --- |
| `init(rq)` | `sched_init()` 选定调度类并设置最大时间片后 | 初始化空队列、计数和算法所需的附加状态。 |
| `enqueue(rq, proc)` | 进程首次就绪、被唤醒，或当前进程仍可运行并参与下一轮选择时 | 按策略插入进程，更新队列归属和数量，按需补充时间片。 |
| `pick_next(rq)` | `schedule()` 安排好当前进程的去向后 | 返回获选的进程，队列为空时返回 `NULL`。Stride 还会更新获选进程的累计值。 |
| `dequeue(rq, proc)` | 框架选出普通进程后，切换上下文之前 | 摘下节点，清除所属队列并减少队列计数。 |
| `proc_tick(rq, proc)` | 普通进程运行期间发生时钟中断时 | 按策略更新运行时间或剩余时间片，在需要时设置 `need_resched`。 |

**为什么要把这五个操作组织成一组函数指针？** 入队、选取和出队必须使用同一套队列规则。假如 `wakeup_proc()` 直接调用 `RR_enqueue()`，而我们只把 `schedule()` 中的选取函数换成 `stride_pick_next()`，刚唤醒的进程就会被放进链表，选取时却要去斜堆里找。即使有进程就绪，调度器也可能选不到它。

使用函数指针后，框架通过同一个 `sched_class` 访问 `enqueue`、`pick_next` 和 `dequeue`。初始化时选定调度类，这三个操作以及队列初始化、时钟处理就都有了对应的实现，各调用处也无需分别判断当前使用哪种算法。

##### 2. 运行队列结构体分析

在本组的 Lab5 代码中，`sched.h` 只声明了 `schedule()` 和 `wakeup_proc()`，还没有独立的 `struct run_queue`。Lab6 保留了用于管理进程的 `proc_list`，另设 `run_queue` 管理正在等待 CPU 的进程。

| 比较项 | Lab5 | Lab6 |
| --- | --- | --- |
| 查找范围 | 遍历 `proc_list`，逐个判断 `state` | 从已入队的可运行进程中选择 |
| PCB 中的节点 | `list_link` | 保留 `list_link`，另有 `run_link` 与 `lab6_run_pool` |
| 运行中的普通进程 | 仍在全局链表中 | 仍在全局链表中，已从运行队列摘下 |
| 队列状态 | 调度时临时查找候选者 | `proc_num` 记录等待进程数，`max_time_slice` 给出时间片上限 |

**运行队列同时支持链表和斜堆，是因为两种算法对“下一个进程”的定义不同。** 假设 P2 已在等待，P1 刚用完时间片，重新入队时 P1 的 `lab6_stride` 小于 P2。两种算法会作出不同的选择。

- **RR 按入队顺序选 P2。** `rq->run_list` 是双向循环链表的表头。P1 通过自己的 `run_link` 插到队尾，P2 仍在队首。尾插、查看队首和摘下队首都只需要常数时间。
- **Stride 按累计值选 P1。** 如果沿用 RR 的链表顺序，就要遍历队列才能找到最小值。Stride 用 `rq->lab6_run_pool` 指向斜堆根节点，进程通过 PCB 中的同名节点加入斜堆。入队和出队时维护堆序，选取时直接读取堆顶。

两种结构共用 `proc_num` 和 `max_time_slice`。一次启动只选用一个调度类，因此同一个就绪进程无须同时挂在链表和斜堆上。

##### 3. 调度器框架函数分析

**框架负责判断进程何时可以参与调度、何时需要切换，调度类负责组织就绪进程并决定选谁。** 对照两个实验的 `sched.c`，可以看到这两部分工作是怎样分开的。

| 函数 | Lab5 的行为 | Lab6 的变化 |
| --- | --- | --- |
| `sched_init()` | 没有该函数，调度时直接使用进程管理模块维护的 `proc_list`。 | 选定调度类，设置全局队列和最大时间片，再调用 `sched_class->init(rq)`。链表或斜堆如何初始化由所选算法决定。 |
| `wakeup_proc()` | 把进程置为 `PROC_RUNNABLE` 并清除 `wait_state`，下次遍历全局链表就能找到它。 | 刚转为可运行的非当前进程还要通过 `sched_class_enqueue()` 入队。框架检查进程状态以避免重复入队，插入位置由 `enqueue()` 决定。 |
| `schedule()` | 从当前位置沿 `proc_list` 向后查找，选取遇到的第一个可运行进程。 | 仍可运行的普通进程重新入队，由 `pick_next()` 选出下一进程，再由 `dequeue()` 将其移出。队列为空时选 `idleproc`，是否调用 `proc_run()` 由框架判断。 |

以父进程等待子进程为例，`do_wait()` 把父进程置为 `PROC_SLEEPING`，这时 `schedule()` 会跳过它的入队操作。子进程退出时，`wakeup_proc()` 把父进程恢复为 `PROC_RUNNABLE`。如果只沿用 Lab5 的唤醒代码，父进程虽然已经就绪，却不会出现在 Lab6 的运行队列里。补上统一的入队调用后，RR 会把它放到队尾，Stride 会把它插入斜堆，父子进程的等待和退出代码都可以保持原样。

##### 4. 调度类初始化流程

内核从 `entry.S` 的 `kern_entry` 开始执行，启用 Sv39 分页，设置启动栈，再跳转到 `kern_init()`。从这里到第一次调度的调用顺序如下。

```text
kern_init()
  ├─ 清零 BSS，初始化控制台并输出内核信息
  ├─ dtb_init() → pmm_init() → pic_init() → idt_init() → vmm_init()
  ├─ sched_init()
  │    ├─ 初始化 timer_list，令 sched_class 指向 default_sched_class
  │    ├─ rq 指向静态队列 __rq，设置 max_time_slice = 5
  │    └─ sched_class->init(rq) → RR_init(rq)，输出调度类名称
  ├─ proc_init() → 建立 idleproc，创建并唤醒 initproc
  └─ clock_init() → intr_enable() → cpu_idle() → schedule()
```

**默认使用 RR 的决定发生在 `sched_init()` 中。** `default_sched.c` 定义了结构体变量 `default_sched_class`，其中 `.init` 指向 `RR_init`，`.enqueue` 指向 `RR_enqueue`，其余三个成员也分别指向 RR 的实现。`default_sched.h` 通过 `extern` 声明这个变量，`sched.c` 引入该头文件后，就可以用 `sched_class = &default_sched_class;` 取得整组函数指针。接下来的 `sched_class->init(rq)` 实际调用 `RR_init(rq)`，把链表头初始化为自环，并将 `proc_num` 清零。

`sched_init()` 必须在 `proc_init()` 之前完成。创建 `initproc` 时，`kernel_thread()` 会经 `do_fork()` 调用 `wakeup_proc()`，此时就要用到 `RR_enqueue()` 和已经初始化的链表。随后 `cpu_idle()` 检查到 `idleproc->need_resched` 为 1，第一次调用 `schedule()`，从队列中选出 `initproc`。

##### 5. 进程调度流程及 need_resched 的作用

**`need_resched` 用来记录当前进程是否有待处理的调度请求。** 时钟中断到来时，调度类可以先提出请求，等内核准备返回用户态时再处理。进程因等待而阻塞或已经退出时，则必须立即让出 CPU，直接调用 `schedule()`。

```mermaid
flowchart TD
    W["新建进程或等待条件满足"] --> U["wakeup_proc 恢复可运行状态"]
    U --> V["新就绪的非当前普通进程调用 enqueue"]
    V --> Q["在运行队列中等待选择"]
    T["时钟中断"] --> H["__alltraps → trap → trap_dispatch → interrupt_handler"]
    H --> K["设置下一次时钟事件，ticks 加一"]
    K --> P{"sched_class_proc_tick 中当前进程是 idleproc 吗？"}
    P -->|否| PT["调用 proc_tick，RR 和 Stride 在时间片耗尽时置位 need_resched"]
    P -->|是| IT["直接置位 idleproc 的 need_resched"]
    PT --> RT{"本次中断来自用户态？"}
    RT -->|否| KR["返回被中断的内核代码，保留调度请求"]
    RT -->|是| EX{"当前进程有退出标志？"}
    Y["用户进程调用 yield，do_yield 置位 need_resched"] --> EX
    EX -->|是| D["do_exit 将进程置为僵尸状态"]
    EX -->|否| R{"need_resched 是否置位？"}
    R -->|否| B["恢复原进程的用户现场"]
    R -->|是| S["schedule 保存并关闭中断，清除调度请求"]
    D --> S
    WT["do_wait 等待子进程，将当前进程置为睡眠状态"] --> S
    IT --> I["返回 cpu_idle 后检查到调度请求"]
    I --> S
    S --> A{"当前进程仍可运行且不是 idle？"}
    A -->|是| E["enqueue 将当前进程重新入队"]
    A -->|否| N["pick_next 选择下一进程"]
    E --> N
    Q -.-> N
    N --> F{"选到了普通进程？"}
    F -->|是| G["dequeue 将获选进程移出队列"]
    F -->|否| J["选择 idleproc"]
    G --> C["增加 next 的 runs"]
    J --> C
    C --> X{"next 与 current 不同？"}
    X -->|是| L["proc_run 切换页表，刷新 TLB，调用 switch_to"]
    X -->|否| M["恢复中断状态，当前进程继续执行"]
    L --> O["从目标进程保存的上下文或首次入口继续执行"]
```

假设 P1 正在用户态运行，时间片还剩 1 tick，P2 已在 RR 队列中等待。时钟中断使 P1 的时间片降到 0，`RR_proc_tick()` 把 `P1->need_resched` 置为 1。此时 `current` 仍是 P1。`trap()` 在返回用户态前检查到这个标志，调用 `schedule()`。后者先关中断并清零标志，表示已经开始处理这次请求。

`RR_enqueue()` 把 P1 放到 P2 后面，`RR_pick_next()` 返回队首的 P2，`RR_dequeue()` 再将 P2 摘下。由于 P2 和当前进程不同，`proc_run()` 更新 `current` 和 `satp`，刷新 TLB，再由 `switch_to()` 保存 P1 的内核上下文并恢复 P2 的上下文。等 P1 下次获选，它会从上次切换出去的位置继续执行，恢复中断状态，最终经 `__trapret` 和 `sret` 返回用户态。

如果当时没有 P2，P1 仍会重新入队、获选并出队。这次调度请求同样得到了处理，只是 `next == current`，可以省去上下文切换。

##### 6. 调度算法切换机制

**当前框架便于切换算法，因为只有 `sched_init()` 需要指定使用哪个调度类。** 选定之后，进程唤醒、时钟中断和重新调度都通过同一个 `sched_class` 调用对应的函数。以已经实现的 RR 和 Stride 为例，只需在 `kern/schedule/sched.c` 中改一行，重新编译并启动内核。

```diff
-    sched_class = &default_sched_class;
+    sched_class = &stride_sched_class;
```

以 `schedule()` 中的 `sched_class_pick_next()` 为例，它内部执行的是 `return sched_class->pick_next(rq);`。切换前，`RR_pick_next()` 返回链表队首的进程。切换后，`stride_pick_next()` 选中斜堆中累计值最小的进程，更新其累计值后返回。两个函数都返回进程指针，队列为空时都返回 `NULL`，因此 `schedule()` 可以沿用原来的出队、空队列处理和上下文切换逻辑。时钟中断也仍然只需调用 `sched_class_proc_tick(current)`。

**添加新算法时，主要工作在于实现这组接口并准备算法需要的数据。** 以本次接入 Stride 为例，具体分为三步。

1. **准备调度数据。** 如果算法需要额外的进程或队列状态，就要在 `proc.h` 或 `sched.h` 中补充字段。Lab6 已提供斜堆节点、`lab6_stride`、`lab6_priority` 和斜堆根指针，我们在 `alloc_proc()` 中初始化进程字段，在 `stride_init()` 中把堆根置空。
2. **实现调度类。** 在 `default_sched_stride.c` 中实现比较函数 `proc_stride_comp_f()` 和五个调度回调，用这些回调定义 `stride_sched_class`。`default_sched.h` 已提供相应的 `extern` 声明，Makefile 也已包含 `kern/schedule/` 目录下的源文件，这两处都可以直接沿用。
3. **选用新调度类。** 按上面的方式修改 `sched_init()`。重新启动时，`stride_init()` 会在第一个普通进程入队前建好空队列，因此无须把 RR 链表中已有的进程逐个转移到斜堆。串口输出 `sched class: stride_scheduler` 后，再用 `priority` 观察各进程的计算次数如何随优先级变化。


### 功能模块二　RR 时间片轮转

**负责人**　2411333-吴卓彦

#### 模块功能描述

实现位于 `code/kern/schedule/default_sched.c`，调度框架负责判断进程是否就绪、处理 idle 和切换上下文，RR 负责队列顺序和剩余时间片。

| 函数或对象              | 实现与边界条件                                                                                                                                                                           |
| ----------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `RR_init()`           | 将 `run_list` 初始化为自环哨兵，`proc_num` 清零。`max_time_slice` 非正时补为 `MAX_TIME_SLICE`，已有的正值配置继续生效。                                                          |
| `RR_enqueue()`        | 确认 `proc->rq` 为空且 `run_link` 是自环，防止重复入队。用 `list_add_before()` 插到哨兵前，即队尾，同时设置 `proc->rq`、增加计数。时间片耗尽或超过上限时补满，有效余量继续保留。 |
| `RR_dequeue()`        | 核对所属队列、节点和计数，用 `list_del_init()` 将节点移出并恢复自环，同时清空 `proc->rq`、减少计数。                                                                                 |
| `RR_pick_next()`      | 队列非空时用 `le2proc()` 从首节点取出 PCB，队列为空时返回 `NULL`。框架随后调用 `dequeue()`，选取本身不改变队列。                                                                   |
| `RR_proc_tick()`      | 仅递减正的剩余时间片，到 0 时设置 `need_resched`。后续 tick 不把时间片减成负数。正在执行的进程已经出队，所以这里不检查 `proc->rq`。                                                  |
| `default_sched_class` | 以 `RR_scheduler` 为名称绑定五个回调，与官方测试的名称检查一致。                                                                                                                       |

**Lab 5 与 Lab 6 的 `schedule()` 对照**

小组 Lab 5 从当前进程在全局 `proc_list` 中的位置向后扫描，绕回时跳过哨兵，并用 `PROC_RUNNABLE` 挑选下一进程。Lab 6 把就绪进程交给独立运行队列。按当前框架的接入约定，`schedule()` 先清除当前进程的调度标记，将仍可运行的当前进程交给 `enqueue()`，然后调用 `pick_next()` 和 `dequeue()`。空队列时由框架回退到 idle。若沿用 Lab 5 的扫描，实际选择顺序会绕过调度类，已选进程的队列节点也不会同步移除，进而破坏 `run_link`、`proc->rq` 与 `proc_num` 的一致性。

#### Spec 与提示词设计

我先核对 `sched_class` 的五个接口和官方 RR 测试，再把两处容易遗漏的约定写进 Spec。官方测试把全零的队列直接传给 `RR_init()`，因此初始化需要自行补默认上限。选取和移除分别由两个回调负责，因此连续查看队首应返回同一个进程，等待框架调用 `dequeue()` 后才推进到下一项。

#### 最终提示词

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

#### 实现迭代过程

1. **代码生成与静态审查。** AI 按 Spec 只修改 `default_sched.c`，将 `YOUR CODE` 替换为学号。逐项核对队尾入队、队首查看、出队后恢复自环、队列计数和时间片耗尽的行为。
2. **首次整机评分与定位。** 我在 WSL 执行 `make grade`，评分脚本完成测试注入，随后停在 `gmake build-priority failed`。失败后在其临时目录中确认生成了 `obj/kern/schedule/default_sched.o`。这次已编译到 RR 对象文件，整机还未启动。继续核对源码发现 `interrupt_handler()` 和系统调用包装函数仍有迁移缺口。当时保留 RR 改动，公共框架补齐后的小组实测见[第五节](#lab6-tests)。

![AI 按 Spec 实现 RR 调度模块的记录](./pic/lab6-rr-ai-implementation.png)

#### 课程原理分析与拓展思考

同优先级的 CPU 密集型任务持续就绪时，RR 让它们轮流获得 CPU，单个任务用完时间片就交出处理器。时间片短，交互任务通常能更快得到首次响应，代价是更频繁的调度和上下文切换。时间片长，切换开销较少，短时间内的执行顺序更接近 FIFO，短任务可能等到长任务用完一整片。当前实现的时间片为 5 tick，该值是实验设定。

优先级 RR 可以在提示词中要求每个优先级维护一条队列，优先从最高非空优先级选取，同一优先级内继续轮转。同时明确高优先级就绪时的抢占规则、进程优先级变化后的重新入队，以及用老化缓解低优先级长期等待的条件。当前 Lab 6 使用单核运行队列和本地中断保护。扩展到多核时，提示词还要定义每核队列、队列锁及加锁顺序、跨核唤醒和重调度通知，并明确负载均衡、迁移和 CPU 亲和性的规则。

### 功能模块三　斜堆版 Stride 调度

**负责人：** 2410690－王睿瑜

#### 模块功能描述

实现位于 `code/kern/schedule/default_sched_stride.c`，保留标记 `//lab6 function3 2410690`。

| 函数或对象                                                           | 作用                                                                    |
| -------------------------------------------------------------------- | ----------------------------------------------------------------------- |
| `proc_stride_comp_f(void *a, void *b)`                             | 从两个斜堆节点取得 PCB，比较 32 位 stride 的逻辑顺序                    |
| `stride_init(struct run_queue *rq)`                                | 初始化运行队列，堆根置空、队列计数清零                                  |
| `stride_enqueue(struct run_queue *rq, struct proc_struct *proc)`   | 设置必要的 stride 基准和时间片，插入斜堆，同步堆根、计数和 `proc->rq` |
| `stride_dequeue(struct run_queue *rq, struct proc_struct *proc)`   | 校验队列归属与斜堆节点关系，删除并重置节点，同步计数和队列指针          |
| `stride_pick_next(struct run_queue *rq)`                           | 空堆返回 `NULL`，否则选中堆顶并为其增加一步 stride                    |
| `stride_proc_tick(struct run_queue *rq, struct proc_struct *proc)` | 扣减正数剩余时间片，耗尽时设置 `need_resched`                         |
| `stride_sched_class`                                               | 把五个回调接入调度框架                                                  |

设进程的优先级为 $p$，选中后的步长为 `max(1, BIG_STRIDE / p)`，其中 `BIG_STRIDE = 2^31 - 1`。优先级为 0 时按 1 处理。调度器每次选择 stride 最小的进程。若多个进程持续就绪，每次被选中后都用完相同长度的时间片，优先级越高的进程，其 stride 增长越慢，因而被选中的次数越多。

设第 $i$ 个进程被选中 $n_i$ 次，步长为 $s_i$，它相对起点增加了 $n_i s_i$。因为每轮推进当前最小值，持续参与竞争的进程之间的累计值差维持在有限范围内。随着运行时间增长，初始偏移和这部分差距对累计量的影响逐渐减小，因而 $n_i/n_j$ 接近 $s_j/s_i$。结合 $s_i$ 近似等于 `BIG_STRIDE / priority_i`，即可解释长期调度次数及 CPU 时间近似正比于优先级。整数除法和提前让出 CPU 都会影响实测比例。

比较器计算两个 `uint32_t` stride 的模 $2^{32}$ 差值。差值为 0 时返回 0，差值最高位为 1 时返回 -1，其余返回 1。比较成立的前提是参与比较的真实差距小于 $2^{31}$。例如 `0xFFFFFFFE - 0x00000002` 对应的 32 位差值是 `0xFFFFFFFC`，因此回绕前的第一个进程排在前面。如果当前真实最小值为 $m$，其余值均在 $[m,m+2^{31}-1]$ 内，把 $m$ 增加至多 $2^{31}-1$ 后，所有值仍在这个范围内。新建和刚唤醒的进程对齐堆顶的 stride。队列为空时以非 idle 当前进程的 stride 为基准，缺少该基准时从 0 开始。当前进程重新入队时保留已累计的值。

`pick_next()` 更新堆顶的键值后，框架须在同一临界区内立即调用 `dequeue(next)`。删除斜堆根节点时只需要合并它的两棵子堆，原根的键值不参与这次合并。队列状态、时间片和这段调用顺序一同构成调度类与框架之间的接口约定。

#### 最终提示词

```text
请在我的个人分支 lab6-wangruiyu 上实现南开大学 ucore RISC-V Lab6
功能模块三：斜堆版 Stride 调度器。请直接编辑源文件。

开始前运行 git rev-parse --show-toplevel 和 git branch --show-current，
确认仓库是 /mnt/d/大三上/操作系统/Lab6/OS2026_Labs，
当前分支是 lab6-wangruiyu。如果路径或分支不符，请先报告实际结果。

请阅读 code/kern/schedule/ 下的 sched.h、sched.c、default_sched.h，
以及 code/kern/process/proc.h 和 code/libs/skew_heap.h。
本次只修改 code/kern/schedule/default_sched_stride.c。
保留实验标记，并将其写为 `//lab6 function3 2410690`。

实现规格：

1. 实现 proc_stride_comp_f、stride_init、stride_enqueue、stride_dequeue、
   stride_pick_next 和 stride_proc_tick，定义 stride_sched_class，
   将五个调度回调接入该调度类。

2. 使用仓库已有的斜堆实现。初始化时建立空运行队列，入队和出队时同步
   更新堆根、proc_num 和 proc->rq。保留有效的剩余时间片，在时间片已
   耗尽或超过上限时按 max_time_slice 设置。检查重复入队和错误出队。

3. 用 32 位无符号差值处理 stride 回绕，并按斜堆接口约定返回 -1、0 或 1。
   验证 0xFFFFFFFE 应排在 0x00000002 前面，反向比较和相等值也应正确。
   说明如何将参与比较的实际跨度保持在 2^31 以内，以及新进程或长期睡眠的
   进程入队时如何避免旧 stride 破坏这一条件。

4. 从堆顶选择 stride 最小的进程，空队列返回 NULL。选中后按
   BIG_STRIDE / priority 更新 stride。优先级为 0 时按 1 处理，
   步长至少为 1。核对框架是否在同一关中断临界区内紧接着移除选中的堆顶。
   如果 schedule() 尚未补齐，请明确写出联调时所需的调用顺序。

5. 每个时钟节拍扣减当前进程的剩余时间片，耗尽时设置 need_resched。

完成后运行 git diff --check，并尝试单独交叉编译 Stride 对象文件。
如果现有测试可以运行，请验证回绕、入队出队和时间片行为。加权 CPU
份额请用 priority 程序的 QEMU 实测结果验证。如果框架尚未接好，
请列明阻塞位置和待联调项。最后汇报改动、实际执行的命令和检查结果。
不要提交或推送。
```

#### 实现迭代过程

生成前把三个易出错点写进规格：斜堆要求比较器在前项较小时精确返回 -1，模差比较依赖半范围条件，选中的堆顶修改键值后须立即出队。随后检查生成的代码是否逐项满足约定。宿主测试覆盖回绕、队列出入、时间片和错误队列操作，并用 64 位参考模型对照 50,000 次选择，检查比较关系经过反复回绕后的一致性。

整机验证阶段，`make build-priority` 在尚未补齐的 `trap.c` 处停止。当前阶段改用单文件 RISC-V 交叉编译和宿主测试验证 Stride 本身。框架完成后，再以 QEMU 中的 `priority` 进程计数验证长期加权份额。

### Challenge 1　FIFO、非抢占式 SJF 与调度对照实验

**负责人**　2411333-吴卓彦

#### 1. 调度策略的核心实现

`code/kern/schedule/default_sched_fifo_sjf.c` 导出 `fifo_sched_class` 和 `sjf_sched_class`。两个类共用链表初始化、队尾入队和指定节点出队的代码。`proc_tick()` 保留当前调度标记和时间片，由框架继续处理阻塞、退出和主动让出。

- **FIFO** 在需要调度时查看队首，选择和队列操作均为 $O(1)$。主动让出后仍就绪的进程，以及阻塞后再次唤醒的进程，按框架约定从队尾进入。
- **SJF** 用 PCB 的 `sjf_last_burst_ticks` 保存上次 CPU 运行段长度，值为 0 时采用 5 tick 的初始估计。每次从队首向后扫描，用 $O(n)$ 时间选择估计值最小的进程。只有找到严格更短的一项才替换候选，因此同估计按入队顺序选。
- **SJF 的运行段采样** 从选中进程出队时开始，在下一次 `pick_next()` 中、`current` 仍指向上一进程时结算。小于 1 tick 的运行按 1 计，空队列也会结算。当前进程主动让出并已经重新入队时，先更新估计，再参与这次选择。

#### 2. 对照负载和测量口径

`code/user/schedbench.c` 按固定顺序运行三种场景，共创建 9 个工作进程。每段采用固定次数的计算循环，子进程返回可复现的校验值，父进程回收后再打印任务映射。三种策略使用相同的工作量和创建顺序。

| 场景           | 负载设计                                                             | 需要观察的现象                                                                                     |
| -------------- | -------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------- |
| 同批短长混合   | 按中、短、长的顺序创建三个任务，每个任务包含两段计算，段间主动让出。 | 首次调度时 SJF 的初值相同。后续比较应能体现上一次运行时长，估计相同时保持 FIFO 顺序。              |
| 长任务先到     | 先创建一个长任务，再创建两个短任务，各做一段连续计算。               | 对比 FIFO 的护航效应和 RR 的短任务响应。非抢占式 SJF 已选中的长任务也会继续运行，直至交出 CPU。    |
| 短任务分批到达 | 长任务先创建，两个短任务计划在场景开始后 30 ms 和 80 ms 释放。       | 记录计划释放、父进程实际发起创建和内核真实入队之间的偏差。有限批次可以比较等待，无法观察无限饥饿。 |

`sched_bench.c` 在内存中记录 `READY`、`RUN`、`DONE`，待进程回收后集中输出。响应时间取首次 `RUN` 减首次 `READY`，周转时间取 `DONE` 减首次 `READY`，累计就绪等待对每段 `READY → RUN` 求和。RR 抢占后的重新入队也计入等待。`analyze_schedbench.py` 将串口日志转换为逐任务数据、场景汇总、选取证据和证据覆盖情况四张 CSV。与实际调度无关的计划释放迟滞单列，获选次数也单列，因为选回当前进程可能没有发生上下文切换。

#### 3. Spec 与提示词设计

我将扩展任务分成策略实现和对照实验两轮。第一轮明确 FIFO/SJF 共用队列边界、SJF 的 5-tick 初值和运行段结算时机。第二轮规定同一工作量、三处采样点、日志格式和异常数据的拒绝条件。完整的 Spec 与过程记录见[提示词汇总](prompt.md#challenge1-spec)。

#### 4. 最终提示词

##### FIFO 与非抢占式 SJF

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

##### 调度对照实验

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

#### 5. 实现迭代过程

1. **策略实现与静态审查。** AI 新增 FIFO/SJF 策略文件，在 `proc.h` 追加运行段字段。审查重点是同估计值保持入队顺序，以及主动让出后立刻使用更新值。公共框架接入点另记在 `report/schedbench-integration.md`。
2. **工作负载与分析器校验。** AI 新增工作负载、内核采样模块和分析器。构造日志中的任务在 tick 2 首次就绪、5 首次获选、8 重新入队、10 再次获选、14 结束。分析器得到响应 3、周转 12、累计就绪等待 5 tick，并拒绝缺少 `DONE`、缓冲区溢出和 SJF 估计不符的日志。SJF 构造日志也覆盖了初值并列、历史估计和按入队顺序决胜。这些数据只用于核对分析器。

![AI 实现 FIFO 与非抢占式 SJF 的记录](./pic/lab6-fifo-sjf-ai-implementation.png)

![AI 实现调度对照实验的记录](./pic/lab6-schedbench-ai-implementation.png)

#### 6. 测试与验证

| 验证项                  | 当前结果                                                                                                        |
| ----------------------- | --------------------------------------------------------------------------------------------------------------- |
| RR 官方评分与 QEMU 轮转 | 小组 `make grade` 得分 60/60，接入对照实验后复跑仍为 60/60。`priority` 的五个计算计数接近，归一化结果为 `1 1 1 1 1`。见[第五节](#lab6-tests)。 |
| 对照实验试测            | RR 试测通过。9 个任务完成，采集到 67 条事件，缓冲区未溢出，内存检查通过。`long_first` 的长任务 3 次获选。        |
| 三种策略的量化结果      | RR、FIFO、SJF 各完成 3 轮，每轮 9 个任务，合计 81 条有效任务记录。定量结果见[第五节对照实验](#lab6-schedbench-results)。 |

RR 试测时，`long_first` 的长任务 PID 6 在 tick 38 获选，运行满 5 个 tick 后于 tick 43 重新入队。两个短任务随后获选，长任务在 tick 44、49 再次获选，最终在 tick 51 退出。分批场景的短任务计划在 30 ms 和 80 ms 释放，实际入队分别在场景开始后 50 ms 和 110 ms，说明需要按事件记录的真实入队时间计算就绪等待。本轮用于校准，保留 [原始日志](./schedbench-logs/rr-pilot.log) 和 [逐任务统计](./schedbench-csv/rr-pilot/tasks.csv)。

![RR 对照实验试测结束，67 条事件和内存检查通过](./pic/lab6-schedbench-rr-pilot.png)

#### 7. 与操作系统原理的对应

FIFO 实现开销低，适合运行时间相近、交互要求较低的任务。长任务先到时，实测短任务一直等到先执行的长任务结束，体现了护航效应。非抢占式 SJF 适合有可用运行时长估计且关注总体等待或周转的批处理负载。本次同批短长混合场景中，SJF 的累计就绪等待和周转均值最低，首次响应均值最高。RR 通过周期切换给短任务提前运行的机会，在长任务先到时缩短了短任务响应。当前实验只采用固定的 5-tick 时间片，无法据此得出最佳时间片大小或上下文切换开销。

本次实现在单核运行队列上对比三种策略。真实系统中的跨核负载均衡、CPU 亲和性和实时截止期调度由其他机制处理，超出这组实验的覆盖范围。

### Challenge 2　简化 CFS 调度

**负责人：** 2410690－王睿瑜

#### 模块功能描述

| 文件                                       | 改动                                                 |
| ------------------------------------------ | ---------------------------------------------------- |
| `code/kern/schedule/default_sched_cfs.c` | 实现 `cfs_sched_class` 及五个回调                  |
| `code/kern/process/proc.h`               | 为每个进程增加独立的 64 位 `vruntime`              |
| `code/kern/schedule/sched.h`             | 为运行队列增加 `min_vruntime`                      |
| `code/kern/schedule/default_sched.h`     | 声明 `cfs_sched_class`                             |
| `code/CMakeLists.txt`                    | 登记 CFS 源文件。Makefile 通过扫描调度目录纳入该文件 |

`cfs_enqueue()` 把就绪进程放到链表尾部，`cfs_pick_next()` 从头扫描，选出 `vruntime` 最小的进程，最小值相同时保留最先入队者。选择函数只返回进程，实际删除由框架调用 `cfs_dequeue()` 完成。入队和出队同步维护链表、`proc_num` 和 `proc->rq`。

`cfs_proc_tick()` 把运行时间按权重折算到 `vruntime`。本实现每 tick 的增量是 `max(1, 2^20 / weight)`，其中权重来自 `lab6_priority`，0 按 1 处理。高权重进程在运行相同 tick 数时积累的虚拟时间较少，因此在持续竞争中获得较多 CPU 时间。同时，每个 tick 扣减剩余时间片，耗尽后由调度框架重新选择。整数刻度会带来舍入误差，极大权重可能对应相同的最小增量。

`cfs_update_min_vruntime()` 根据正在运行的进程和就绪进程的最小虚拟运行时间推进队列基准。仅有一个进程运行时，即使就绪队列为空，基准仍可随该进程的记账前进。新建或被唤醒的进程入队时，取其原 `vruntime` 与当前基准中的较大者。这样，休眠期间形成的历史差距不会使唤醒进程在回到队列后连续补跑。当前进程因重新调度而入队时，保留已经记入的运行时间。

#### 最终提示词

```text
请在南开大学 ucore RISC-V Lab6 的个人分支 lab6-wangruiyu 上实现
Challenge 2：简化 CFS 调度器。请直接编辑代码。

先用 git rev-parse --show-toplevel、git branch --show-current 和
git status --short --branch 确认目标仓库与分支。
仓库根目录是 /mnt/d/大三上/操作系统/Lab6/OS2026_Labs。
当前分支必须是 lab6-wangruiyu。若不一致，请停止写入并报告。
当前工作区有已完成的 Stride 实现，请保留该文件及其他已有改动。

请先阅读实际的 sched.h、sched.c、default_sched.h、proc.h、
proc.c 和 Makefile，并按现有 struct sched_class 接口实现以下规格：

1. 在 code/kern/schedule/ 中实现独立的 cfs_sched_class。
   复用现有运行队列链表，线性查找 vruntime 最小的进程。
   pick_next 只选进程，由框架调用 dequeue。相同 vruntime 时
   优先选择先入队者。同步维护 run_link、proc_num 和 proc->rq。

2. 为进程保存独立的 64 位 vruntime，检查新进程字段的初始化路径。
   以 lab6_priority 作为权重，0 按 1 处理。在 proc_tick 中按
   固定整数刻度除以权重来增加 vruntime，确保每 tick
   增量至少为 1。同时扣减实际时间片，耗尽时设置 need_resched。

3. 维护单调不减的 min_vruntime。推进基准时考虑当前运行进程和
   已就绪进程，覆盖只有一个进程运行、等待队列为空的情形。
   新建或唤醒的进程入队时，把 vruntime 至少抬到 min_vruntime。
   当前进程重新入队时保留已累计的值。
   在解释中说明这怎样避免长期睡眠的进程醒来后集中补跑。

4. 调度类对外声明和必要字段尽量复用现有组织方式。保留 sched_init
   当前的默认选择。若 PCB 初始化或调度框架还需要 A 同学补齐，
   请列出具体位置和接入要求。

5. 运行 git diff --check，尝试单独交叉编译 CFS 对象文件。
   在宿主测试中验证同权重进程交替运行、持续可运行进程的加权 tick
   份额，以及一个进程长期睡眠、另一个继续运行、前者醒来后的
   vruntime 和实际首次调度情况。记录测得的 tick 数和测试条件。
   检查现有内核是否有可用的睡眠或阻塞唤醒接口。如果 QEMU 联调
   被框架依赖阻塞，请区分宿主模拟已验证的行为与整机待验证的行为。

最后汇报修改的文件、实际执行的命令、测得的结果和待联调项。
不要提交或推送。
```

#### 实现迭代过程

先明确每个实际运行 tick 如何计入虚拟时间，再把“仅有一个进程持续运行、另一个进程长期睡眠”的场景放入测试。这个场景可以检验就绪链表为空时 `min_vruntime` 是否仍然推进。生成代码后通过了 CFS 对象文件交叉编译、同权重与加权测试、唤醒测试以及已有 Stride 回归测试。

当前框架中 `wakeup_proc()` 已提供唤醒入队入口，宿主测试可以模拟阻塞与唤醒时序。当前版本的 `SYS_sleep` 只有编号，`do_wait()` 也尚未实现，真实内核环境中的阻塞与唤醒验证仍待联调。

---

<a id="lab6-tests"></a>

## 五、测试与验证

补齐中断处理、系统调用和 `do_wait()` 后，我们在 WSL 的 `code/` 目录下重新编译内核。先用默认的 RR 调度器运行 `exit`，再运行课程评分和各调度类的用户程序。

### 5.1 基础启动与进程管理验证

默认配置下执行 `make qemu`，内核加载 `RR_scheduler` 并运行 `exit`。父进程等待 PID 3 的子进程退出，随后输出 `waitpid 3 ok.`、`exit pass.` 和 `init check memory pass.`，父子进程的等待与回收正常完成。

![图 1　RR 下启动内核并运行 exit](./pic/lab6-rr-exit.png)

### 5.2 官方评分测试

执行 `make grade` 后，RR 和 Stride 调度器的注入测试、`priority` 程序及内核初始化输出检查均为 `OK`，总分为 **60/60**。

![图 2　Lab6 官方评分结果](./pic/lab6-make-grade.png)

完成 Challenge 1 的策略切换和采样接入后，我在联调分支上以默认配置再次执行 `make grade`。终端显示 RR 与 Stride 调度器检查均为 `OK`，总分仍为 **60/60**。这次回归验证了接入后的普通构建。

![接入 schedbench 后的官方评分回归，60/60](./pic/lab6-schedbench-make-grade.png)

### 5.3 RR 时间片轮转测试

执行 `make clean && make build-priority && make qemu`。五个子进程的优先级从 1 到 5，计算次数都在 98 万至 99.2 万之间，程序输出 `1 1 1 1 1`，符合 RR 等时间片轮转的预期。

![图 3　RR 下五个子进程的计算次数](./pic/lab6-rr-priority.png)

### 5.4 Stride 加权调度测试

切换到 `stride_sched_class`，重新编译并运行同一个 `priority` 程序。优先级从 1 增加到 5 时，计算次数从 39.2 万逐级增加到 118.4 万，程序输出 `1 1 2 2 3`。本次运行中，优先级高的进程完成了更多计算。

![图 4　Stride 下五个子进程的计算次数](./pic/lab6-stride-priority.png)

### 5.5 CFS 加权调度与阻塞唤醒测试

切换到 `cfs_sched_class` 后，分别使用 `make build-priority`、`make build-exit` 和 `make build-waitkill` 构建镜像。每次构建前执行 `make clean`，构建后执行 `make qemu`。

**加权调度。** `priority` 输出 `1 2 3 3 4`。权重为 1 的子进程完成了 29.6 万次计算，权重为 5 的子进程完成了 126 万次，计算量随权重增加。

![图 5　简化 CFS 下的 priority 测试](./pic/lab6-cfs-priority.png)

**等待与唤醒。** `exit` 中父进程先进入等待，子进程退出后，父进程恢复执行并取得正确的退出码。串口依次输出 `waitpid 3 ok.` 和 `exit pass.`。

![图 6　简化 CFS 下父进程等待并回收子进程](./pic/lab6-cfs-exit.png)

**终止与回收。** `waitkill` 中第二个子进程先后对正在等待的父进程和忙等的第一个子进程调用 `kill()`。串口输出 `kill parent ok.`、`kill child1 ok.`，最后通过内存回收检查。

![图 7　简化 CFS 下的 waitkill 测试](./pic/lab6-cfs-waitkill.png)

### 5.6 不同调度算法的实验结果对比

下表按优先级列出三次 `priority` 测试中父进程收集到的计算次数（`acc`）。最后一行是程序以优先级 1 的进程为基准计算并取整后的相对值。

| 子进程优先级 | RR | Stride | 简化 CFS |
| ---: | ---: | ---: | ---: |
| 1 | 992,000 | 392,000 | 296,000 |
| 2 | 992,000 | 576,000 | 580,000 |
| 3 | 980,000 | 796,000 | 776,000 |
| 4 | 984,000 | 976,000 | 976,000 |
| 5 | 992,000 | 1,184,000 | 1,260,000 |
| **sched result** | **1 1 1 1 1** | **1 1 2 2 3** | **1 2 3 3 4** |

在相同负载下，RR 的五个计数接近，Stride 和简化 CFS 的计数都随优先级递增。

<a id="lab6-schedbench-results"></a>

### 5.7 RR、FIFO 与非抢占式 SJF 的对照实验

在 `44c627d` 基线加入 `schedbench` 接入代码之后，在 WSL 上用单核 QEMU `virt` 镜像运行同一负载。RR、FIFO 和 SJF 分别冷启动 3 轮，每轮按相同的创建顺序和计算迭代数完成三种场景，每个场景 3 个任务。时间以模拟内核的 tick 计，用户时钟每 tick 报告 10 ms。分析以一轮中的工作进程为单位，用日志文件名和 PID 唯一标识。控制父进程和内核线程不进入统计。先前的 `rr-pilot.log` 单独用于校准。

九份正式日志均有完成标记和内存检查通过记录。81 个任务的入队、获选、结束记录完整，工作量与退出校验值相符，正式轮次无剔除。三种策略分别有 44、30、28 次多个工作任务同时就绪的选取，可见候选中的实际获选与预期分别 **44/44、30/30、28/28** 一致。这里的候选仅指已采集的工作进程。详见[原始日志](./schedbench-logs/)和[选取证据](./schedbench-csv/selection_evidence.csv)。

**表 1　各场景下三种策略的时间指标，单位为 tick。** 每行汇总 3 轮、9 个任务。单元格为任务均值（最大值）。响应从首次入队计至首次获选，周转从首次入队计至结束，累计就绪等待为所有入队至获选的时长之和。完整输出见[逐任务数据](./schedbench-csv/tasks.csv)和[分场景汇总](./schedbench-csv/summary.csv)。

| 场景 | 策略 | 首次响应 | 周转时间 | 累计就绪等待 |
| --- | --- | ---: | ---: | ---: |
| 同批短长混合 | RR | 3.44（6） | 25.89（51） | 11.78（18） |
| 同批短长混合 | FIFO | 3.33（6） | 30.33（42） | 17.67（26） |
| 同批短长混合 | SJF | 5.89（10） | 20.67（46） | 8.44（19） |
| 长任务先到 | RR | 3.56（6） | 9.56（19） | 3.89（6） |
| 长任务先到 | FIFO | 9.33（18） | 14.44（19） | 9.33（18） |
| 长任务先到 | SJF | 9.67（17） | 14.67（18） | 9.67（17） |
| 短任务分批到达 | RR | 2.89（6） | 15.56（40） | 3.22（6） |
| 短任务分批到达 | FIFO | 10.44（19） | 26.78（54） | 11.22（19） |
| 短任务分批到达 | SJF | 12.33（17） | 25.33（48） | 12.89（17） |

![图 8　RR、FIFO 和 SJF 在三种场景下的时间均值](./pic/lab6-schedbench-metrics.png)

- **同批短长混合。** SJF 的平均周转为 20.67 tick、平均就绪等待为 8.44 tick，均为本场景三种策略的最低值。它的首次响应均值为 5.89 tick，高于 RR 的 3.44 和 FIFO 的 3.33。第三轮 SJF 的中等任务初次以 5 tick 的估计获选，运行 4 tick 后让出 CPU。新估计为 4，低于仍在等待的两个任务的默认值 5，所以中等任务立即再次获选。短任务在这一轮首次运行晚于中等任务，体现了历史估计与冷启动共同作用。见 [`sjf-3.log`](./schedbench-logs/sjf-3.log) 的事件 1 至 11。
- **长任务先到。** 单看每种策略的 6 条短任务记录，RR 的平均首次响应为 5.17 tick，FIFO 为 13.83，SJF 为 14.33。RR 的长任务在三轮中分别获选 4、3、4 次，FIFO 和 SJF 的长任务每轮只获选 1 次。这个场景里，进程首次竞争时 SJF 的估计相同，长任务先入队并先运行。RR 的时间片使短任务在长任务结束前获得 CPU。
- **短任务分批到达。** RR 的平均首次响应为 2.89 tick。短任务计划在场景开始后 30 和 80 ms 释放，RR 的内核入队时刻在三轮中均为 50 和 100 ms，SJF 均为 30 和 80 ms，FIFO 两个短任务实际同 tick 入队，三轮分别为 170、150 和 170 ms。FIFO 的最大入队迟滞为 140 ms。响应和等待统计从实际入队开始，父进程的释放迟滞单列。当前数据无法确定把入队时刻固定一致后，三种策略的差异会有多大，也无法确认是否会发生无限饥饿。

![图 9　SJF 第三轮的估计值、结束标记和内存检查](./pic/lab6-schedbench-sjf-formal.png)

每种策略只有三轮，表中数字用于描述本次实验。短任务在同一 tick 内开始和结束时可能被记为 0 tick 的运行段。用这些数据无法判断小于一个 tick 的时间差、其他负载上的总体优劣或上下文切换的实际开销。

---

## 六、实验总结与收获

### 6.1 对操作系统的理解

#### 实验知识点与 OS 原理的对应

| 原理知识 | 在本次实验中的体现 |
| --- | --- |
| 调度机制与调度策略 | `schedule()` 规定何时入队、选取和出队。RR 看队首，Stride 看堆顶，选择规则由调度类给出。 |
| 进程状态与就绪队列 | uCore 的 `PROC_RUNNABLE` 同时涵盖正在运行和等待 CPU 的进程。区分两者还要看 `current` 和队列归属。 |
| 抢占与调度时机 | 时钟中断使内核有机会收回 CPU。普通进程的时间片耗尽时先设置 `need_resched`，从用户态陷入的执行流在返回前处理该请求。 |
| 阻塞与唤醒 | 父进程调用 `do_wait()` 后可能在时间片尚有剩余时阻塞。子进程退出会唤醒父进程，父进程再次获选后才继续检查等待条件。 |
| 上下文切换 | `trapframe` 保存陷入前的寄存器和返回地址，`context` 保存内核切换所需的寄存器。若重新选中自己，执行了调度但没有发生上下文切换。 |
| 调度公平性 | RR 按时间片轮转，Stride 按获选次数和步长累计，简化 CFS 按实际经过的 tick 和权重累计虚拟运行时间。进程主动让出 CPU 时，获选次数和实际运行时长可能不同。 |
| 非抢占式调度 | FIFO 按入队顺序执行，SJF 用上一段 CPU 运行时长估计下一段。估计误差会影响选取顺序，首次运行的任务还没有可用的历史记录。 |
| 临界区保护 | 在单核上，局部关中断可以保护选取和出队之间的队列状态。若其他处理器也能操作同一队列，还需要处理跨核互斥。 |

#### OS 原理中重要但本实验未涉及的知识点

当前内核只维护一条运行队列。多核系统还要决定进程放在哪个核心上、什么时候迁移，以及如何在负载均衡和缓存局部性之间取舍。实验里的优先级用于分配 CPU 份额，也没有给任务规定完成期限。实时任务的可调度性分析、锁竞争引起的优先级反转及优先级继承，都需要在现有模型上增加相应的约束。

### 6.2 AI 协作开发的经验

书写提示词应该要尽量以模块作为单位，这次在实现功能模块一时，由于任务书中这个模块包括三个子任务，所以在代码编写书写提示词时是依据任务进行拆分，此时就可以明显感受到书写的不便利性，每个任务要修改的代码量很少，并且AI需要的最小上下文重复很多，拆开后需要与AI进行多轮交互，不仅提示词书写繁琐而且浪费成本资源。
