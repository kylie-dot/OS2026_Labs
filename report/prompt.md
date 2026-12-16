# Lab6 提示词汇总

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

| 阶段 | 实际现象 | 处理与结果 |
| --- | --- | --- |
| 接口核对 | 比较器返回值要符合斜堆的 `== -1` 判断，选中时更新键值会改变堆顶的原排序依据。 | 比较器明确返回 `-1`、`0` 或 `1`。由框架在同一临界区立即删除已选堆顶，删根只合并其子堆。 |
| 编译与边界测试 | 需要核对回绕前后顺序、队列状态与连续调度结果。 | RISC-V 单文件交叉编译通过。回绕正向、反向、相等分别返回 `-1`、`1`、`0`，与 64 位参考模型对照的 50,000 次选择一致。 |
| 整机验证 | `make build-priority` 在 `trap.c` 缺少中断和异常处理函数处停止。 | 已取得宿主测试结果。待框架补齐后启用 Stride，运行 `priority` 并记录各进程的原始 `acc`。 |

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

| 阶段 | 实际现象 | 处理与结果 |
| --- | --- | --- |
| 记账与唤醒场景检查 | 长期睡眠测试需要覆盖只有 B 运行、就绪链表为空的阶段。 | 运行进程每个 tick 参与基准更新。A 唤醒时 `vruntime` 从 2,097,152 抬到 10,487,857,152。B 再运行 3 ticks 后选中 A，A 用完保留的 3 ticks 后交回给 B。 |
| 编译及公平性测试 | 需要核对新调度类能否独立编译，以及是否影响 Stride。 | CFS 对象文件交叉编译、Stride 宿主回归均通过。同权重进程在 40 ticks 内各运行 20 ticks。权重为 1、2、3、4、5 的进程分别运行 10,000、20,000、30,000、40,000、50,000 ticks。 |
| 整机验证 | `make qemu` 在 `trap.c` 构建失败。当前骨架缺少可用于整机验证的阻塞路径。 | 补齐 PCB 初始化、`schedule()` 与时钟中断后验证加权份额；接通实际阻塞路径后，再测唤醒到首次获调度的 tick 数。 |

### 统稿核对说明

测试数据来自宿主程序调用实际调度回调的结果。QEMU 的加权份额与内核实际阻塞唤醒结果待联调后补入。
