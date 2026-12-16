## 四、实验内容与实现

### 功能模块三　斜堆版 Stride 调度

**负责人：** 2410690－王睿瑜

#### 模块功能描述

实现位于 `code/kern/schedule/default_sched_stride.c`，保留标记 `//lab6 function3 2410690`。

| 函数或对象 | 作用 |
| --- | --- |
| `proc_stride_comp_f(void *a, void *b)` | 从两个斜堆节点取得 PCB，比较 32 位 stride 的逻辑顺序 |
| `stride_init(struct run_queue *rq)` | 初始化运行队列，堆根置空、队列计数清零 |
| `stride_enqueue(struct run_queue *rq, struct proc_struct *proc)` | 设置必要的 stride 基准和时间片，插入斜堆，同步堆根、计数和 `proc->rq` |
| `stride_dequeue(struct run_queue *rq, struct proc_struct *proc)` | 校验队列归属与斜堆节点关系，删除并重置节点，同步计数和队列指针 |
| `stride_pick_next(struct run_queue *rq)` | 空堆返回 `NULL`，否则选中堆顶并为其增加一步 stride |
| `stride_proc_tick(struct run_queue *rq, struct proc_struct *proc)` | 扣减正数剩余时间片，耗尽时设置 `need_resched` |
| `stride_sched_class` | 把五个回调接入调度框架 |


设进程的优先级为 $p$，选中后的步长为 `max(1, BIG_STRIDE / p)`，其中 `BIG_STRIDE = 2^31 - 1`。优先级为 0 时按 1 处理。调度器每次选择 stride 最小的进程。若多个进程持续就绪，每次被选中后都用完相同长度的时间片，优先级越高的进程，其 stride 增长越慢，因而被选中的次数越多。

设第 $i$ 个进程被选中 $n_i$ 次，步长为 $s_i$，它相对起点增加了 $n_i s_i$。因为每轮推进当前最小值，持续参与竞争的进程之间的累计值差维持在有限范围内。随着运行时间增长，初始偏移和这部分差距对累计量的影响逐渐减小，因而 $n_i/n_j$ 接近 $s_j/s_i$。结合 $s_i$ 近似等于 `BIG_STRIDE / priority_i`，即可解释长期调度次数及 CPU 时间近似正比于优先级。整数除法和提前让出 CPU 都会影响实测比例。

比较器计算两个 `uint32_t` stride 的模 $2^{32}$ 差值。差值为 0 时返回 0，差值最高位为 1 时返回 -1，其余返回 1。比较成立的前提是参与比较的真实差距小于 $2^{31}$。例如 `0xFFFFFFFE - 0x00000002` 对应的 32 位差值是 `0xFFFFFFFC`，因此回绕前的第一个进程排在前面。如果当前真实最小值为 $m$，其余值均在 $[m,m+2^{31}-1]$ 内，把 $m$ 增加至多 $2^{31}-1$ 后，所有值仍在这个范围内。新建和刚唤醒的进程对齐堆顶的 stride。队列为空时以非 idle 当前进程的 stride 为基准，缺少该基准时从 0 开始。当前进程重新入队时保留已累计的值。

`pick_next()` 更新堆顶的键值后，框架须在同一临界区内立即调用 `dequeue(next)`。删除斜堆根节点时只需要合并它的两棵子堆，原根的键值不参与这次合并。队列状态、时间片和这段调用顺序一同构成调度类与框架之间的接口约定。

#### 最终提示词

~~~text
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
~~~

#### 实现迭代过程

生成前把三个易出错点写进规格：斜堆要求比较器在前项较小时精确返回 -1，模差比较依赖半范围条件，选中的堆顶修改键值后须立即出队。随后检查生成的代码是否逐项满足约定。宿主测试覆盖回绕、队列出入、时间片和错误队列操作，并用 64 位参考模型对照 50,000 次选择，检查比较关系经过反复回绕后的一致性。

整机验证阶段，`make build-priority` 在尚未补齐的 `trap.c` 处停止。当前阶段改用单文件 RISC-V 交叉编译和宿主测试验证 Stride 本身。框架完成后，再以 QEMU 中的 `priority` 进程计数验证长期加权份额。

### Challenge 2　简化 CFS 调度

**负责人：** 2410690－王睿瑜

#### 模块功能描述

| 文件 | 改动 |
| --- | --- |
| `code/kern/schedule/default_sched_cfs.c` | 实现 `cfs_sched_class` 及五个回调 |
| `code/kern/process/proc.h` | 为每个进程增加独立的 64 位 `vruntime` |
| `code/kern/schedule/sched.h` | 为运行队列增加 `min_vruntime` |
| `code/kern/schedule/default_sched.h` | 声明 `cfs_sched_class` |
| `code/CMakeLists.txt` | 登记 CFS 源文件。Makefile 通过扫描调度目录纳入该文件 |


`cfs_enqueue()` 把就绪进程放到链表尾部，`cfs_pick_next()` 从头扫描，选出 `vruntime` 最小的进程，最小值相同时保留最先入队者。选择函数只返回进程，实际删除由框架调用 `cfs_dequeue()` 完成。入队和出队同步维护链表、`proc_num` 和 `proc->rq`。

`cfs_proc_tick()` 把运行时间按权重折算到 `vruntime`。本实现每 tick 的增量是 `max(1, 2^20 / weight)`，其中权重来自 `lab6_priority`，0 按 1 处理。高权重进程在运行相同 tick 数时积累的虚拟时间较少，因此在持续竞争中获得较多 CPU 时间。同时，每个 tick 扣减剩余时间片，耗尽后由调度框架重新选择。整数刻度会带来舍入误差，极大权重可能对应相同的最小增量。

`cfs_update_min_vruntime()` 根据正在运行的进程和就绪进程的最小虚拟运行时间推进队列基准。仅有一个进程运行时，即使就绪队列为空，基准仍可随该进程的记账前进。新建或被唤醒的进程入队时，取其原 `vruntime` 与当前基准中的较大者。这样，休眠期间形成的历史差距不会使唤醒进程在回到队列后连续补跑。当前进程因重新调度而入队时，保留已经记入的运行时间。

#### 最终提示词

~~~text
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
~~~

#### 实现迭代过程

先明确每个实际运行 tick 如何计入虚拟时间，再把“仅有一个进程持续运行、另一个进程长期睡眠”的场景放入测试。这个场景可以检验就绪链表为空时 `min_vruntime` 是否仍然推进。生成代码后通过了 CFS 对象文件交叉编译、同权重与加权测试、唤醒测试以及已有 Stride 回归测试。

当前框架中 `wakeup_proc()` 已提供唤醒入队入口，宿主测试可以模拟阻塞与唤醒时序。当前版本的 `SYS_sleep` 只有编号，`do_wait()` 也尚未实现，真实内核环境中的阻塞与唤醒验证仍待联调。