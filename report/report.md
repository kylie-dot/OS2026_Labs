# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab 5：用户程序 |
| **小组成员** | 2411333-吴卓彦、2410690-王睿瑜、2413497-姚嘉乐|
| **完成日期** | 2026-12-02 |

### 小组分工

| 成员 | 代码与实验任务 | 报告任务 |
|------|----------------|----------|
| 2410690-王睿瑜（A） | 功能模块一：系统调用入口、分发与包装函数；功能模块四：退出、让出 CPU、终止请求；Lab3 Trap 汇编与时钟中断迁移；双 GDB 跟踪 `ecall` / `sret`。 | 前置 Trap 迁移、模块一、模块四和双 GDB 调试章节；特权级切换、系统调用与进程退出原理。 |
| 2413497-姚嘉乐（B） | 功能模块二：用户进程创建、ELF 装载、首次进入用户态与等待回收；Lab4 线程、调度与上下文切换迁移；Challenge 2 预加载分析；代码合并和整机联调。 | 整体逻辑主线、模块二、Challenge 2、最终评分与联调记录；进程加载和等待原理。 |
| 2411333-吴卓彦（C） | 功能模块三：地址空间与进程复制；Lab2/Lab4 物理内存和页表迁移；Challenge 1 COW 实现、`cowtest`、状态机及 Dirty COW 分析。 | 模块三、Challenge 1、虚拟内存与 COW 原理、未覆盖知识点；报告统稿与提交前核对。 |

---

## 一、实验目的

本实验的主要目的是：

1. 理解用户态通过 `ecall` 陷入内核、系统调用分发与 `sret` 返回的完整过程，并用双 GDB 观察模拟器中的实现。
2. 实现用户 ELF 装载和首次进入用户态，贯通 `fork`、`exec`、`wait`、`exit`、`yield` 与 `kill` 的进程生命周期。
3. 实现基于页表写保护与缺页异常的 COW，验证父子进程写入隔离，分析状态转换、引用计数和 Dirty COW 类风险。
4. 通过 Spec、独立提示词、源码审查和实验者实测，核对 AI 生成代码与预期行为。

---

## 二、实验环境

各成员实际使用的 AI 工具如下；工具与模型名称保留本人提供的信息。

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|------|------------|---------|------|
| 2411333-吴卓彦 |  Claude Code（终端 Agent）| GPT-6.1Sol | 无 |
| 2413497-姚嘉乐 | vscode | codex sol6.2 | 无 |
| 2410690-王睿瑜 | vscode | codex sol6.2 | 无 |

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

Lab4 已经能创建并调度内核线程。Lab5 在这个基础上让第一个用户程序拥有自己的用户地址空间和用户栈，从 U 态开始执行，并通过系统调用请求内核服务。用户进程随后可以创建子进程、等待退出码，内核负责记录退出状态并完成资源回收。

`kern_init()` 先初始化物理内存、Trap 入口和虚拟内存，再由 `proc_init()` 建立 `idleproc` 和 `initproc`。进入空闲循环后，调度器选中 `initproc`，由它创建执行 `user_main()` 的过渡内核线程。`user_main()` 选中嵌入镜像的 ELF，`load_icode()` 装好用户代码、数据和栈，再借助 Lab3 的 Trap 返回路径进入用户态。此后用户程序发出的 `ecall` 还会通过同一套 Trap 机制返回内核。

```text
kern_init → pmm_init → pic_init → idt_init → vmm_init → proc_init
          → clock_init → intr_enable → cpu_idle → schedule → proc_run → switch_to
          → forkret → forkrets → __trapret → sret → kernel_thread_entry → init_main
init_main → kernel_thread(user_main) → 调度到 user_main
          → kernel_execve → do_execve → load_icode
          → forkrets → __trapret → sret → 用户态 _start
用户态 ecall → Trap → 系统调用分发 → fork / exit / wait 等内核处理
子进程 exit → 记录退出码并唤醒父进程 → 父进程 wait → 回收子进程
```

### 3.2 功能的逐步实现

1. **功能模块一**建立 U 态与 S 态之间的系统调用通路。Trap 入口保存用户现场，分发器根据系统调用号选择处理函数，再把返回值写回 `a0`。首次启动和运行中的陷阱返回共用汇编恢复路径。
2. **功能模块二**实现用户程序装载与等待。先给过渡内核线程建立用户映像，再把 ELF 入口和用户栈顶写入 Trap 帧，通过 `sret` 启动第一个用户程序。`do_wait()` 负责等待子进程并回收剩余资源。
3. **功能模块三**实现进程复制。`do_fork()` 在创建子进程执行现场的同时安排地址空间复制，使父子从同一条系统调用返回到各自的运行现场，并分别获得子 PID 和 `0`。
4. **功能模块四**完善退出、主动让出 CPU 和终止请求。以 `exit` 用例为例，子进程退出时先释放用户地址空间、记录退出码并唤醒父进程。父进程通过 `waitpid()` 取得退出码，最后释放子进程的内核栈和 PCB。

为了便于协作，小组实际实现时按模块接口并行开发，最后统一进行完整测试。

---

## 四、实验内容与实现

<!-- 
说明：本部分按照 exercises 文档中的练习顺序组织
每个功能模块或者练习中可能包含多项任务，请根据实际情况调整
-->
### 前置实验迁移：Trap 汇编入口、返回与时钟中断

**负责人：** 2410690-王睿瑜

#### 模块功能描述

| 位置 | 实现与理解 |
| --- | --- |
| `trapentry.S` | `__alltraps` 保存现场后把栈上的 `trapframe` 地址作为 C 参数交给 `trap()`。恢复时根据保存的 `sstatus.SPP` 设置 `sscratch`。返回 U 态时为下次陷入预留内核栈地址，返回 S 态时保持内核态入口约定。恢复寄存器和 `sepc` 后执行 `sret`。 |
| 时钟中断 | 识别 S 态时钟中断后设置下一次时钟事件、累加 `ticks`，并在存在当前进程时设置 `need_resched`。从用户态陷入时，`trap()` 在返回用户态前检查此标志并调度。 |


#### 最终提示词

```text
[PROMPT]
在 RISC-V uCore Lab5 中补全 code/kern/trap/trapentry.S 的 Lab3 迁移区域。
实现 __alltraps 与 RESTORE_ALL，使内核可以处理来自 U 态和 S 态的 Trap。

[RELY]
阅读 trapentry.S 现有的 SAVE_ALL、trap.h 的 trapframe、riscv.h 的
REGBYTES 与 SSTATUS_SPP。检查 forkrets 和 __trapret 的衔接。

[GUARANTEE]
只编辑 trapentry.S 的指定区域，保持 trapframe 布局和已有汇编符号。
用 make -C code -B V= obj/kern/trap/trapentry.o 验证，保留真实输出。

[SPECIFICATION]
1. 进入 __alltraps 后保存现场，将当前 sp 作为 trapframe 地址传给 trap。
2. 根据保存的 sstatus.SPP 设置 sscratch，使返回 U 态后可切回内核栈，
   并使来自 S 态的 Trap 继续按内核态约定处理。
3. 恢复 sstatus、sepc、通用寄存器和原 sp，由 sret 完成返回。
```

#### 实现迭代过程

| 阶段 | 实际现象 | 处理与结果 |
| --- | --- | --- |
| 首次编译检查 | `trapentry.o` 和 `trap.o` 显示 `is up to date`。 | AI 帮助判读日志，确认本次复用了已有文件。 |
| 强制复编译 | 使用 `make -C code -B V= ...`，日志显示实际调用 RISC-V GCC。 | 两个目标均重新编译通过。特权级转换的运行证据待双 GDB 补录。 |

### 功能模块一：系统调用入口与分发

**负责人：** 2410690-王睿瑜

#### 模块功能描述

```c
void exception_handler(struct trapframe *tf);
void syscall(void);
```

本模块同时补充九个静态包装函数，分别对应 `exit`、`fork`、`wait`、`exec`、`yield`、`kill`、`getpid`、`putc` 和 `pgdir`。其中 `sys_pgdir()` 按小组约定仅返回 0，未实际打印页表；官方 `pgdir` 用例通过不等于验证了页表遍历输出。

| 位置 | 实现与理解 |
| --- | --- |
| `trap.c` | `trap()` 在分发前将当前进程的 `tf` 指向本次现场，分发后恢复原指针。用户态 `ecall` 进入 `CAUSE_USER_ECALL` 分支，先将 `epc` 加 4，再调用 `syscall()`，使返回地址指向下一条指令。 |
| `syscall.c` | 从 `current->tf` 读取系统调用号 `a0` 和参数 `a1`～`a5`。先检查编号范围与表项，再调用对应的 `sys_*` 包装函数。非法编号返回 `-E_INVAL`，结果写回现场的 `a0`，随寄存器恢复传回用户态。 |

当前模块接入了缺页处理接口。对取指、读或写缺页，若 `current->mm` 存在，则把异常号和故障地址交给 `do_pgfault()`。处理成功保留 `epc`，使返回后重试故障指令。处理失败时输出现场，未处理的内核态异常触发 `panic()`，未处理的用户态异常由 `do_exit(-E_KILLED)` 终止相应进程。缺页处理的实际效果由集成后的实现验证。


#### 最终提示词

```text
[PROMPT]
补全 code/kern/trap/trap.c 里的 Lab3 时钟中断处理和 Lab5 function1
异常分发。以现有 trap() 为入口检查实现。

[RELY]
读取 trap.h、riscv.h、clock.h、syscall.h、proc.h 和小组缺页契约。
do_pgfault 接收 current->mm、RISC-V 异常号及故障地址。
trap() 已负责安装本次 current->tf 和处理返回用户态前的调度。

[GUARANTEE]
保留已有 trap() 主流程和公开接口，保留 function1 标记并填写学号 2410690。
执行 make -C code -B V= obj/kern/trap/trap.o，记录实际编译结果。

[SPECIFICATION]
1. S 态时钟中断重设下一次时钟事件并累加 ticks。有 current 时设置
   need_resched。依据 scause 的最高位区分中断标志与原因编号。
2. CAUSE_USER_ECALL 先推进 epc 4 字节，再调用 syscall()。
3. 取指、读和写缺页在 current->mm 存在时调用 do_pgfault。
   成功则保留 epc 并返回。失败时打印现场，内核态异常 panic，
   用户态异常用 do_exit(-E_KILLED) 退出当前进程。
```

```text
[PROMPT]
只编辑 code/kern/syscall/syscall.c，完成 function1 的 syscall()
和现有分发表对应的九个 sys_* 包装函数。

[RELY]
先读取 code/user/libs/syscall.c、proc.h、unistd.h 和 tools/test_lab5.c，
沿用现有参数类型和接口。按小组约定，sys_pgdir 返回 0。

[GUARANTEE]
保留现有系统调用编号和公开接口，function1 注释填写学号 2410690。
执行 git diff --check 和 make -C code -B V= obj/kern/syscall/syscall.o。

[SPECIFICATION]
1. 从 current->tf 的 a0 读编号，从 a1～a5 依次取参数。
2. 访问分发表前检查编号范围，再检查表项是否为空。
   非法或未实现的编号在 a0 返回 -E_INVAL。
3. 有效调用通过包装函数进入相应内核逻辑，结果写回 a0。
   对照 test_lab5_syscall 检查 SYS_getpid 和调用号 0 的预期行为。
```

#### 实现迭代过程

| 阶段 | 实际现象 | 处理与结果 |
| --- | --- | --- |
| 接口复核 | 审查时需要确认 `do_pgfault()` 的第二个参数。 | 对照小组契约确认直接传递 RISC-V 异常号，保留现有调用。 |
| 源码与编译核对 | `syscall()` 已有函数体，模块标记仍显示 `YOUR CODE`。VS Code 对若干符号画出红线。 | 按要求核对学号标记，以 WSL 的交叉编译结果判断这些符号是否有编译问题。`syscall.o` 强制重编译通过。 |

### 功能模块二：创建加载第一个用户进程

**负责人** 2413497-姚嘉乐

#### 模块功能描述

这一模块接在 Lab4 的线程创建和调度之后。`proc_init()` 创建 `initproc` 后，`init_main()` 启动一个执行 `user_main()` 的内核线程。`user_main()` 在普通启动时选择内嵌的 `exit`，在 `TEST` 配置下选择评分指定的 ELF。

```text
proc_init → init_main → kernel_thread(user_main)
user_main → kernel_execve → do_execve → load_icode
          → forkrets → __trapret → sret → 用户态 _start
子进程退出 → do_exit 标记僵尸并唤醒父进程 → do_wait 写回和回收
```

**装载与地址空间替换。** `load_icode()` 检查 ELF 头与程序头的边界，按 `PT_LOAD` 的虚拟地址和权限创建 VMA 及页映射。它通过内核映射把 `p_filesz` 对应的文件内容复制到目标页，把段内剩余空间清零，供 BSS 等区域使用。用户栈预留 256 页，栈底 1 页留作守卫页，其余 255 页建立 VMA 和用户读写映射。待可加载段和初始栈都准备好后，才启用新页表。`do_execve()` 在解除旧映射前暂存后续还要读取的用户 ELF，按引用计数处理旧地址空间，再完成装载和进程名更新。

**首次返回用户态。** `kernel_execve()` 让新用户映像使用当前进程内核栈顶部的 Trap 帧。`load_icode()` 把 `epc` 设为 `e_entry`、`sp` 设为 `USTACKTOP`，清除 `SPP` 和 `SIE`，设置 `SPIE` 和内核访问用户页所需的 `SUM`。`forkrets()` 先把 `sp` 指向这份帧，`__trapret` 恢复用户栈指针和返回地址，最后由 `sret` 切换到 U 态。

**退出与等待。** `do_wait()` 在关中断状态下查找子进程，并在子进程仍运行时将当前进程设为 `WT_CHILD` 等待，避免在检查和睡眠之间漏掉退出通知。找到僵尸子进程后，先写回退出码，再解除哈希表及进程树登记，最后释放内核栈和 PCB。非法的写回地址被拒绝时，保留子进程供再次等待。`init_main()` 回收所有子进程后核对 PMM 空闲字节与 SLOB 可复用字节的总量，并继续调度。框架的 `kallocated()` 恒返回 0，保留该断言只能做接口兼容检查，不能独立证明无内存泄漏。

#### Spec 与提示词设计

我把任务沿两条调用链来写。一条从装载 ELF 到执行 `sret`，规格中列清楚在哪一步切换页表，以及 `epc`、`sp` 和 `sstatus` 分别应该是什么。另一条从子进程退出到父进程回收，按 PID 是否匹配、子进程是否退出和退出码是否能写回组织条件。`[RELY]` 引用框架已有的线程、内存管理和汇编接口，`[GUARANTEE]` 列出本阶段要实现的六个签名。 

#### 最终提示词

以下是最终完整提示词。

```text
[PROMPT]

在当前工作区的 code/kern/process/proc.c 中完成 Lab5 功能模块二，实现首个用户程序的装载、进入用户态和子进程回收。直接编辑两处剩余的 //lab5 function2 YOUR CODE，将标记中的 YOUR CODE 替换为 2413497，并检查改动和 proc.o 的编译结果。积极且尽可能详细的使用注释，维护代码的良好可读性。

[RELY]

- 已有 alloc_proc()、kernel_thread()、proc_init() 和调度代码。proc_init() 已将 init_main 设为 initproc 的入口。
- ELF 格式以 elf.h 为准。地址空间管理复用 mm_create、setup_pgdir、mm_map、pgdir_alloc_page、exit_mmap、put_pgdir 和 mm_destroy。
- 首次进入用户态复用 forkrets → __trapret → sret。测试选择沿用 KERNEL_EXECVE、KERNEL_EXECVE2 和 Makefile 提供的 TEST、TESTSTART、TESTSIZE。
- 等待和回收沿用 WT_CHILD、PROC_ZOMBIE、PF_EXITING，以及现有的 do_exit、wakeup_proc、unhash_proc 和 remove_links。

[GUARANTEE]

按以下签名实现六个函数。

static int load_icode(unsigned char *binary, size_t size);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
int do_wait(int pid, int *code_store);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
static int user_main(void *arg);
static int init_main(void *arg);

[SPECIFICATION]

实现单元一  load_icode()
Pre-Condition  binary 和 size 描述可读的 ELF 映像，当前进程已有可填写的 Trap 帧。
Post-Condition  校验 ELF 头和可加载段的范围，按段的虚拟地址和权限建立映射。复制 p_filesz 字节，将剩余到 p_memsz 的部分清零。建立用户栈并启用新地址空间。Trap 帧的 epc 取 e_entry，sp 取 USTACKTOP，清除 SPP 和 SIE，设置 SPIE，保留内核访问用户页所需的 SUM。装载失败时回收已取得的资源。

实现单元二  do_execve()
Pre-Condition  当前进程可以经内核启动路径或系统调用传入程序名和 ELF 映像。
Post-Condition  检查用户来源的参数，在解除旧映射前保存后续装载所需的数据。按引用计数释放旧地址空间，调用 load_icode()。成功后更新进程名并返回 0。若旧映像已解除而新映像装载失败，进入进程退出流程。

实现单元三  kernel_execve()
Pre-Condition  当前线程在 S 态，使用内核镜像中的用户 ELF。
Post-Condition  为当前进程内核栈顶的 Trap 帧准备装载上下文，调用 do_execve()。成功后把该帧交给 forkrets()，通过 sret 从 ELF 入口开始执行。

实现单元四  user_main()
Pre-Condition  由 init_main 创建的过渡内核线程已开始执行。
Post-Condition  有 TEST 配置时用 KERNEL_EXECVE2 启动指定程序，普通启动用 KERNEL_EXECVE(exit)。

实现单元五  do_wait()
Pre-Condition  pid 为 0 时等待任一子进程，pid 为正时等待指定的直属子进程。code_store 可以为 NULL。
Post-Condition
- 找不到匹配子进程或 pid 为负时，返回 -E_BAD_PROC。
- 有匹配子进程但还未退出时，以 WT_CHILD 睡眠，唤醒后重新检查。检查和入睡之间要避免漏掉子进程退出。收到 PF_EXITING 时走退出流程。
- 找到僵尸子进程时，先检查并写回退出码，再解除进程登记并释放内核栈和 PCB，返回 0。写回地址非法时返回错误，保留子进程供下次等待。

实现单元六  init_main()
Pre-Condition  initproc 由 proc_init 创建并得到调度。
Post-Condition  记录创建用户线程前的空闲页和内核分配量，创建运行 user_main 的线程，循环等待并回收子进程。回收完成后核对资源计数，按评分脚本输出收尾信息，随后继续调度。
```

#### 实现迭代过程

初次实现后，对用户栈映射约定作了调整：从只预先映射 4 页改为映射 255 页，保留栈底 1 页作为守卫页。

集成测试还发现了 SLOB 缓存扩容与收尾断言之间的冲突：早期 `forktest` 输出功能通过标记后，仍在 `nr_free_pages() == free_pages_before` 处失败。提交 `9790138` 新增 `slob_free_bytes()`，将前后资源检查改为 `nr_free_pages() * PGSIZE + slob_free_bytes()` 相等，既允许空闲空间留在 SLOB 缓存中，也继续检查可用内存总量是否恢复；同一提交补回时钟中断的 `print_ticks()`。之后官方评分截图显示 130/130。因而本模块最终通过验证，但不能把整个实现过程概括为“没有出现问题”。

### 功能模块三：复制用户进程功能（含 Lab2/Lab4 内存底座迁移）

**负责人：** 2411333-吴卓彦

#### 模块功能描述

**需要实现/修改的函数：**

```c
// Lab2 / Lab4 物理内存与页表前置迁移与修复
static void page_init(void);                                                    // kern/mm/pmm.c
int page_insert(pde_t *pgdir, struct Page *page, uintptr_t la, uint32_t perm);  // kern/mm/pmm.c
void page_remove(pde_t *pgdir, uintptr_t la);                                   // kern/mm/pmm.c
void exit_range(pde_t *pgdir, uintptr_t start, uintptr_t end);                  // kern/mm/pmm.c（修复框架缺陷）
// default_pmm.c：First-Fit 分配器与 default_pmm_manager 导出

// Lab5 功能模块三核心函数
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share); // kern/mm/pmm.c
int dup_mmap(struct mm_struct *to, struct mm_struct *from);                         // kern/mm/vmm.c
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);                 // kern/process/proc.c
static void copy_thread(struct proc_struct *proc, uintptr_t stack, struct trapframe *tf); // kern/process/proc.c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);           // kern/process/proc.c
```

**功能说明：**

本模块首先补齐 Lab2 的默认 First-Fit 物理页分配器（保留 `default_pmm_manager` 名称以匹配评分脚本）与 `page_init()`，迁入 Lab4 的 `page_insert()` 与 `page_remove()`（直接复用 `pmm.c` 框架内置的 `page_remove_pte()`），并修复官方框架 `exit_range()` 在 Sv39 三级页表下未检查整张 512 项中间级页目录 `pd0` 导致的提前释放或泄漏问题。

在此之上，按四层调用链完成用户进程复制（`sys_fork → do_fork → copy_mm → dup_mmap → copy_range`）：

- **`do_fork()`**：校验 `nr_process < MAX_PROCESS` 与 `current->wait_state == 0`，依次分配 PCB、内核栈、复制地址空间、通过 `copy_thread()` 在新内核栈顶构造子进程 Trap 帧（设 `a0 = 0` 使子进程 `fork()` 返回 0，设置用户/内核栈指针及 `context.ra = forkret`），随后在关中断临界区内分配 PID、加入哈希表并调用 `set_links()` 接入进程树（`set_links()` 内部已递增 `nr_process`，不重复计数），最后唤醒子进程并返回其 PID；任一步失败均按逆序释放资源。
- **`copy_mm()`**：若 `current->mm == NULL`（内核线程）直接返回 0；若带 `CLONE_VM` 则递增引用计数共享原 `mm`；普通用户 `fork` 则通过 `mm_create()` 与 `setup_pgdir()` 建立新根页表（拷贝 `boot_pgdir_va` 内核映射），在 `lock_mm(oldmm)` 保护下调用 `dup_mmap()`，失败时统一执行 `exit_mmap → put_pgdir → mm_destroy` 回收，成功后设置 `proc->mm = mm` 且 `proc->pgdir = PADDR(mm->pgdir)`。
- **`dup_mmap()`**：按链表顺序克隆父进程的每个 `vma_struct` 并插入子进程 `mm`，随后调用 `copy_range(..., share)` 复制或共享该区间页映射（本组默认置 `share = 1` 启用 Challenge 1 的 COW 机制）。
- **`copy_range()`**：按页遍历 `[start, end)`（遇到空目录项直接跳过 2 MiB `PTSIZE`）。同时实现 `share == false`（分配新页、`page2kva` 拷贝 4 KiB 并 `page_insert`，失败时归还新页）与 `share == true`（COW 只读共享，详见 Challenge 1）。

#### 最终提示词

```text
[PROMPT]

任务
在项目 E:\大三上\OS\OS2026_Labs 的 Lab5 分支上，完成 uCore（RISC-V RV64，Sv39 分页）的以下三部分实现：
1. 补齐物理页分配器（First-Fit）与 Sv39 页映射前置依赖；
2. 实现用户进程复制链路（copy_range、dup_mmap、copy_mm、copy_thread、do_fork）；
3. 实现 Copy-on-Write（COW）写时复制机制（PTE_COW 标志、copy_range 共享只读分支、do_pgfault 写缺页分裂）并新增用户态测试程序 code/user/cowtest.c。

请先阅读 [RELY] 中列出的框架源码，再严格按 [SPECIFICATION] 直接修改项目文件。

操作要求
- code/kern/mm/default_pmm.c：在 //lab2 处实现 First-Fit 分配器，定义非静态 free_area_t free_area; 并在末尾导出 default_pmm_manager；保持 basic_check 和 default_check 不变。
- code/kern/mm/mmu.h：在 PTE_SOFT 旁新增 #define PTE_COW 0x100。
- code/kern/mm/pmm.c：补齐 //lab2 page_init、//lab5 function3 2411333 copy_range、//lab4 page_insert/page_remove，并修复框架原有 exit_range()（末级页表与中间级页目录 pd0 均确认全部 512 项无效后再释放）。
- code/kern/mm/vmm.h：声明 int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr);。
- code/kern/mm/vmm.c：在 //lab5 function3 2411333 处实现 dup_mmap，并在同文件实现 do_pgfault。
- code/kern/process/proc.c：仅在两处 //lab5 function3 2411333 标记处实现 copy_mm、copy_thread、do_fork，不改动其他函数或整文件格式化。
- code/user/cowtest.c：新增跨多页用户态 COW 测试程序（Makefile 自动编译 user/*.c）。

输出要求
直接修改工作区源码，完成后只汇报实际修改的文件/函数与待核对点；请勿在 WSL 编译、运行 QEMU、执行评分或生成测试证据。

[RELY]
- default_pmm.h 已声明 extern free_area_t free_area; 与 default_pmm_manager；pmm.c 已内置 page_remove_pte()，直接复用不重复定义。
- trap.c 已按 extern int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr); 接入缺页异常回调。
- proc.c 已提供 alloc_proc、setup_kstack、put_kstack、setup_pgdir、put_pgdir、get_pid、hash_proc、set_links（内部已递增 nr_process）、forkret；sys_fork 调用 do_fork(0, tf->gpr.sp, tf)。

[GUARANTEE]
- copy_range 同时实现 share==false（深拷贝）与 share==true（COW 只读共享），dup_mmap 默认 share=1。
- COW 严格区分原本可写页（PTE_COW）与原本只读代码段（不加 PTE_COW）；do_pgfault 仅修复合法 COW 写缺页，非法读/写缺页返回 -E_INVAL。
- 所有错误路径完整释放已分配资源，无内存泄漏；学号标记替换为 2411333。

[SPECIFICATION]
1. default_pmm.c：实现 First-Fit 初始化、分配、释放与前后相邻块合并，导出 default_pmm_manager。
2. pmm.c：实现 page_init（DTB 探测、KERNTOP 截断、保留页标记与 init_memmap）、page_insert（同页重映射保 ref、异页调用 page_remove_pte、刷 TLB）、page_remove、修复 exit_range() 整目录 512 项判空。
3. mmu.h & pmm.c：定义 PTE_COW=0x100；copy_range 在 share=true 时对可写/COW 页去 PTE_W 加 PTE_COW，先 page_insert 更新父页表刷 TLB 再映射子页表；原本只读页不加 PTE_COW 直接共享；share=false 时分配新页 memcpy 并映射，失败释放 npage。
4. vmm.h & vmm.c：dup_mmap 按序克隆 VMA 并调用 copy_range(..., 1)；do_pgfault 校验 CAUSE_STORE_PAGE_FAULT 与 USER_ACCESS，持 lock_mm 校验 VMA(VM_WRITE) 与 PTE(PTE_V|PTE_COW && !PTE_W)，ref==1 原地恢复 PTE_W 零拷贝，ref>1 分配拷贝并通过 page_insert 替换，所有退出路径解锁。
5. proc.c：copy_mm 处理内核线程、CLONE_VM 与独立复制（失败 exit_mmap/put_pgdir/mm_destroy）；copy_thread 置 a0=0、兼容用户/内核栈、设置 forkret 上下文；do_fork 校验 MAX_PROCESS 与 wait_state==0，关中断下登记 PID/哈希表/set_links 并唤醒，失败逆序清理。
6. user/cowtest.c：使用 4 页对齐全局数组验证共享读、部分页写分裂隔离、子进程回收后单引用恢复可写、父→子→孙三级嵌套 fork 隔离，输出 cowtest pass.。
```


#### 实现迭代过程

本模块（含 Challenge 1 COW）先经历两轮实现与审查，随后参与整机联调：

##### 第一次迭代（源码预审与边界修正）

**遇到的问题：**
- **问题 1（编译冲突）**：无上下文 AI 在写代码前先阅读框架源码，指出 `code/kern/mm/default_pmm.h:7` 已声明 `extern free_area_t free_area;`，若按初版 Spec 在 `default_pmm.c` 中定义为 `static free_area_t free_area;` 会触发链接属性冲突编译错误。
- **问题 2（官方框架 `exit_range()` 缺陷）**：AI 指出官方框架 `code/kern/mm/pmm.c:259-318` 的 `exit_range()` 仅根据当前 VMA 覆盖的局部 `d0start` 范围判断 `free_pd0`，既可能把同一 1 GiB 目录下仍被其他 VMA 使用的中间级页目录提前释放，又会在遇到空目录项时将 `free_pd0` 置 0 导致空目录泄漏。

**问题解决策略：**
- 针对问题 1：不修改 `default_pmm.h`，改为在 `default_pmm.c` 中定义非静态 `free_area_t free_area;` 与头文件保持一致。
- 针对问题 2：放开 `pmm.c` 中 `exit_range()` 的修改权限，要求仅在末级页表全部 512 项无效时释放末级页表，且仅在扫描整张中间级页目录 `pd0` 全部 512 项均无效后才释放 `pd0` 并清零 `pgdir[PDX1]`。

##### 第二次迭代（代码生成、静态审查与 WSL 实测）

- AI 按修正后的边界一次性完成全部 7 个文件修改，静态核对所有 `//lab5 function3 2411333` 标记、锁平衡与错误回滚均符合 Spec。
- 在 WSL 环境中实测：`make clean && make qemu`（默认 `exit`）与 `make build-cowtest && make qemu` 均一次通过且输出 `init check memory pass.`；`make grade` 通过 12/13 项（123/130），其中 `forktest` 虽已输出全部 32 个子进程日志、`forktest pass.` 及 `all user-mode processes have quit.`，但在 `proc.c:927` 触发了 `assertion failed: nr_free_pages() == free_pages_before`。
- **根因定位**：核对框架 `code/kern/mm/kmalloc.c:147-194` 确认，`forktest` 并发创建 32 个子进程使内核 SLOB 分配器向 `pmm` 额外调用 `alloc_page()` 扩容，而框架的 `slob_free()` 只把释放块挂回内部 `slobfree` 链表复用、永不归还物理页给 `free_page()`，因此该现象并非本模块页泄漏，而是 SLOB 缓存特性与 `init_main` 第 927 行强断言冲突。随后由功能模块二负责人在提交 `9790138` 中调整为 PMM 与 SLOB 可用空间合计检查，最终评分见第五节。

### 功能模块四：其余系统调用功能

**负责人：** 2410690-王睿瑜

#### 模块功能描述

```c
int do_exit(int error_code);
int do_yield(void);
int do_kill(int pid);
```

- **`do_exit(error_code)`** 保护 `idleproc` 和 `initproc`。当前进程有用户地址空间时，先切回启动页表并刷新 TLB，再解除对 `mm` 的引用。引用计数归零才释放该地址空间。随后写入退出码，将当前进程设为 `PROC_ZOMBIE`，唤醒处于 `WT_CHILD` 的父进程，并将现有子进程移交给 `initproc`。若移交的子进程已是僵尸，也唤醒等待中的 `initproc`。最后调度其他进程，等待方通过 `do_wait()` 回收进程结构和内核栈。
- **`do_yield()`** 设置 `current->need_resched` 并返回 0，调度在已有的 Trap 返回路径发生。
- **`do_kill(pid)`** 在中断保护下查找目标并更新标志。找不到进程时返回 `-E_INVAL`，已设置 `PF_EXITING` 时返回 `-E_KILLED`。首次设置退出标志后，若目标处于可中断睡眠则唤醒它，使它有机会进入退出路径。


#### 最终提示词

```text
[PROMPT]
实现 code/kern/process/proc.c 的 function4，即 do_exit、do_yield、do_kill。

[RELY]
阅读 proc.c、proc.h、vmm.h、riscv.h、sched.c、trap.c 和 tools/test_lab5.c。
沿用现有页表切换、mm 引用计数、中断保护和进程树接口。
核对与 do_wait 的回收分工。

[GUARANTEE]
仅修改 proc.c 的 function4 区域，保留公开签名和其他模块，填写学号 2410690。
执行 git diff --check 和 make -C code -B V= obj/kern/process/proc.o。

[SPECIFICATION]
1. do_exit 保护 idleproc 和 initproc。若有当前用户地址空间，先切回
   启动页表并刷新 TLB，再减少 mm 引用计数，最后一个引用才销毁地址空间。
   写入退出码并设置 PROC_ZOMBIE，唤醒正在等待子进程退出的父进程。
   将子进程移交给 initproc，维护双向兄弟链接。有僵尸子进程且 initproc
   正在等待时将其唤醒。用中断保护更新相关状态，最后 schedule()。
   进程结构与内核栈由 do_wait 回收。
2. do_yield 设置 current->need_resched 并返回 0。
3. do_kill 查找目标 PID，找不到返回 -E_INVAL，重复退出请求返回 -E_KILLED。
   第一次有效请求设置 PF_EXITING，仅唤醒处于可中断睡眠的目标。
4. 对照 test_lab5_process_control 检查 do_yield 和 do_kill(-1)。
```

#### 实现迭代过程

| 阶段 | 实际现象 | 处理与结果 |
| --- | --- | --- |
| 确定实现位置 | WSL 未安装 `rg`，改用 `grep` 查询，确认 `function4` 标记与后续宏之间为空。 | 用四段式提示词限定 AI 只补模块四。 |
| 审查和复编译 | 新代码包含 `do_exit()`、`do_yield()`、`do_kill()`，并标记学号 2410690。 | 执行 `git diff --check` 并强制编译 `proc.o`，两项通过。后续集成评分中 `exit`、`spin`、`forktest` 均通过，见第五节。 |


### 分支任务：双 GDB 跟踪系统调用

**负责人：** 2410690-王睿瑜

#### 调试目标与环境

在小组 Lab5 提交 `a0f72fd` 上，使用 QEMU 6.2.0 跟踪一次能够正常返回的 `SYS_putc`。宿主 GDB 调试 QEMU 进程，RISC-V guest GDB 通过 `127.0.0.1:1236` 观察 uCore 的指令和寄存器。本次在宿主侧按函数设置断点并记录调用栈。

#### 调试过程与结果

1. **用户态发起系统调用。** 默认用户程序 `exit` 在打印消息时调用 `SYS_putc`。根据本次构建的用户 ELF 反汇编，在 `0x800102` 设置条件断点 `$a0 == 30`。命中后，当前指令为 `ecall`，`a0` 中保存系统调用号 30。

   ![Guest 停在 SYS_putc 的 ecall 前](./pic/lab5-gdb-guest-ecall.png)

2. **宿主处理陷入。** 在 guest GDB 单步执行 `ecall`，宿主 GDB 命中 `riscv_cpu_do_interrupt()`。宿主停住时，guest 的单步会等待。宿主继续运行后，guest 才能完成这一步。

   ![宿主 GDB 命中异常处理函数](./pic/lab5-gdb-host-ecall.png)

3. **内核准备返回。** `exception_handler()` 将 Trap 帧中的 `epc` 加 4，再调用 `syscall()`。处理结束后，`__trapret` 恢复寄存器并写入 `sepc`。在 `0xffffffffc0200d94` 的 `sret` 前停住时，实测 `sepc = 0x800106`、`SPP = 0`、`a0 = 0`。`SPP = 0` 表示将返回 U 态。

4. **单步执行 `sret`。** 宿主 GDB 命中 `helper_sret()`，调用栈中可见 `code_gen_buffer` 和 `cpu_exec`。宿主继续运行后，guest 的 `pc` 变为 `0x800106`，与原 `ecall` 地址相差 4，`a0` 仍为 0。下一条用户指令 `sd a0,28(sp)` 将保存返回值。

   ![宿主 GDB 命中 helper_sret 并记录调用栈](./pic/lab5-gdb-host-sret.png)

   ![Guest 执行 sret 后回到下一条用户指令](./pic/lab5-gdb-guest-return.png)

#### 调试中的问题与处理

小组源码初次编译在 `kmalloc.c:92` 遇到整数地址传给指针参数的诊断。本次使用 `make V= DEFS=-Wno-error=int-conversion bin/ucore.img` 完成构建，未编辑源文件。宿主侧直接由 GDB 启动 QEMU，避开了附加已有进程时遇到的 `ptrace` 权限问题。guest GDB 设置 `set remotetimeout unlimited`。如果 guest 停在 `si` 等待，先在宿主 GDB 确认停点并恢复 QEMU，再读取 guest 结果。


#### QEMU 源码与 TCG 翻译流程

以下是对 QEMU `v6.2.0` 源码的阅读分析，与前面的实测截图分开说明。截图命中的是运行期函数，不能据此声称已经在翻译函数中单步停住。

`ecall` 的翻译入口是 `trans_ecall()`，它通过 `generate_exception()` 生成设置 guest PC、调用异常 helper 的 TCG 操作。[特权指令翻译源码](https://github.com/qemu/qemu/blob/v6.2.0/target/riscv/insn_trans/trans_privileged.c.inc#L19)、[异常生成源码](https://github.com/qemu/qemu/blob/v6.2.0/target/riscv/translate.c#L143)。

生成的代码执行时，`helper_raise_exception()` 记录异常并退出当前执行路径；随后 `riscv_cpu_do_interrupt()` 按异常原因与委托配置处理陷入，保存 `sepc`、`scause`，更新状态与特权级，并转到异常入口。返回地址加 4 是 uCore 的 `exception_handler()` 完成的，不是硬件在陷入时自动加 4。[异常 helper](https://github.com/qemu/qemu/blob/v6.2.0/target/riscv/op_helper.c#L25)、[陷入处理](https://github.com/qemu/qemu/blob/v6.2.0/target/riscv/cpu_helper.c#L899)。

`sret` 的翻译入口 `trans_sret()` 生成调用 `helper_sret()` 的操作并结束当前翻译块。运行期 helper 校验权限，读取 `sepc`，按 `SPP` 恢复特权级、按 `SPIE` 恢复中断使能，再返回目标 PC。本次调用栈中的 `code_gen_buffer → helper_sret` 支持“已生成的宿主代码调用运行期 helper”这一解释。[返回指令翻译](https://github.com/qemu/qemu/blob/v6.2.0/target/riscv/insn_trans/trans_privileged.c.inc#L69)、[返回 helper](https://github.com/qemu/qemu/blob/v6.2.0/target/riscv/op_helper.c#L69)。

TCG 将 guest 指令转换为中间操作，再生成宿主代码并缓存为翻译块（TB）。重复执行可复用 TB，所以在 guest 指令处停住以后才设置 `trans_ecall()` 断点，未必会再次命中翻译阶段。需要观察翻译时应在新一轮运行中提前设置断点；运行期的异常与返回函数则对应实际执行。

这与此前双 GDB 地址翻译实验处在同一执行框架：guest 的访存指令也经过 TCG，运行时访问软件 TLB，未命中时进入 MMU 页表翻译；区别在于前次关注地址和权限，本次关注异常、CSR 与特权级。

**证据边界：**现有截图记录了 `ecall` 的 PC 和调用号、宿主陷入函数、`sret` 前 `sepc/SPP/a0` 以及返回后的 PC 和返回值；未展示陷入入口的 `scause`、`sepc`、完整 `sstatus`，也未展示翻译函数断点。对这些字段和翻译过程的解释来自代码阅读，不作为已截图的实测值。


### Challenge 1：Copy on Write（COW）机制实现、状态机设计与 Dirty COW 分析

**负责人：** 2411333-吴卓彦

#### 1. COW 核心实现设计

为了避免 `fork()` 时立即深拷贝全部用户物理页带来的时间与内存开销，本组在 `copy_range()`、`dup_mmap()`、`mmu.h` 和 `vmm.c` 中实现了完整的 RISC-V Sv39 写时复制机制：

1. **软件标志位设计（`code/kern/mm/mmu.h`）**：利用 Sv39 页表项第 8～9 位软件保留位 `PTE_SOFT`（`0x300`），定义 `#define PTE_COW 0x100`，用于精确区分“原本可写、因 COW 临时撤销 `PTE_W` 的共享页”与“原本就是只读的代码段/常量段页面”。
2. **`fork` 阶段只读共享（`code/kern/mm/pmm.c` `copy_range`）**：当 `share == true` 时：
   - 若源页表项包含 `PTE_W` 或已包含 `PTE_COW`，构造 `cow_perm = (perm & ~PTE_W) | PTE_COW`，先调用 `page_insert(from, page, start, cow_perm)` 将父进程该页更新为只读 COW 并刷新父进程 TLB，再调用 `page_insert(to, page, start, cow_perm)` 将同一物理页映射到子进程（`page_insert` 自动将 `page->ref` 加 1）；
   - 若源页原本即为只读页（无 `PTE_W` 且无 `PTE_COW`，如 `.text` / `.rodata`），不添加 `PTE_COW`，直接以原只读权限共享映射，防止对代码段的非法写入被误判为 COW。
3. **写缺页处理与双分支恢复（`code/kern/mm/vmm.c` `do_pgfault`）**：
   - `trap.c` 捕获页错误后，只要 `current != NULL && current->mm != NULL` 即先调用 `do_pgfault(current->mm, (uint32_t)tf->cause, tf->tval)`。这样既能接住 U 态用户指令触发的写缺页，也能透明接住 S 态内核替用户进程写回数据（如 `do_wait()` 中 `copy_to_user()` 往父进程只读 COW 用户栈写退出码）时硬件触发的 `CAUSE_STORE_PAGE_FAULT`。
   - `do_pgfault()` 仅接受 `error_code == CAUSE_STORE_PAGE_FAULT` 且页对齐地址落在 `USER_ACCESS` 内的请求；持 `lock_mm(mm)` 后依次校验 `find_vma(mm, addr)` 存在且含 `VM_WRITE`、末级 PTE 含 `PTE_V | PTE_COW` 且无 `PTE_W`，不满足一律解锁返回 `-E_INVAL`（确保 `faultread`、`faultreadkernel` 等非法访问被正确终止）。
   - 校验通过后按引用计数走两条路径：
     - **`page_ref(page) == 1`（单引用零拷贝恢复）**：其他共享进程均已退出或先一步分裂，当前进程已独占该物理页，直接调用 `page_insert(mm->pgdir, page, la, perm_rw)` 原地恢复 `PTE_W`、清除 `PTE_COW` 并刷新 TLB；
     - **`page_ref(page) > 1`（多引用写时分裂）**：调用 `alloc_page()` 分配新页，通过 `page2kva()` 拷贝 4 KiB 内容，再调用 `page_insert(mm->pgdir, npage, la, perm_rw)` 替换映射——`page_insert()` 自动将新页引用置 1、对旧页调用 `page_remove_pte()` 递减引用并刷新 TLB。

#### 2. COW 页面有限状态自动机（FSM）

以单个进程的 PTE 及其指向物理页的引用计数为对象。一个进程解除映射后，它的 PTE 已无效；只有所有引用都撤销、物理页引用计数归零时，该页才回到分配器。

```text
UNMAPPED --装载可写页--> PRIVATE_RW (W=1,COW=0,ref=1)
PRIVATE_RW --fork、父子撤销W--> SHARED_COW_RO (W=0,COW=1,ref>=2)
SHARED_COW_RO --再次fork--> SHARED_COW_RO (ref++)
SHARED_COW_RO --其他映射释放或分裂，旧页ref降至1--> EXCLUSIVE_COW_RO (W=0,COW=1,ref=1)
SHARED_COW_RO --当前进程写缺页、复制新页--> PRIVATE_RW (新页ref=1)
EXCLUSIVE_COW_RO --当前进程写缺页、原地恢复W--> PRIVATE_RW
任一映射 --exit/exec/unmap--> UNMAPPED (旧物理页ref--，ref=0才释放)
真正只读页 SHARED_RO (W=0,COW=0) --用户写入--> 拒绝并终止进程
```

| 当前状态 | 触发事件与条件 | 动作 | 目标状态 |
| :--- | :--- | :--- | :--- |
| `UNMAPPED` | 装载可写段/栈 | 分配物理页，建立可写映射 | `PRIVATE_RW` |
| `PRIVATE_RW` | `fork()`，原页含 `PTE_W` | 父子撤销 W、设置 COW，共享物理页，增加引用并刷新父表 TLB | `SHARED_COW_RO` |
| `SHARED_COW_RO` | 再次 `fork()` | 新增一个共享映射，`ref++` | `SHARED_COW_RO` |
| `SHARED_COW_RO` | 其他共享者解除映射或先分裂，旧页 `ref` 降至 1 | 保持当前 PTE 的只读 COW 标记 | `EXCLUSIVE_COW_RO` |
| `SHARED_COW_RO` | 合法 COW 写缺页，`ref > 1` | 分配并复制新页，替换当前映射，旧页 `ref--` | 当前映射为 `PRIVATE_RW`；旧页仍由其余映射持有 |
| `EXCLUSIVE_COW_RO` | 合法 COW 写缺页，`ref == 1` | 原地恢复 W、清除 COW、刷新 TLB | `PRIVATE_RW` |
| `SHARED_RO` | 用户试图写真正只读页 | 拒绝缺页请求，终止非法访问进程 | 进入退出回收 |
| 任意已映射状态 | `exit` / `exec` / `unmap` | 撤销该 PTE，物理页 `ref--`，仅 `ref==0` 时释放 | 当前映射为 `UNMAPPED` |

#### 3. COW 专项测试（`code/user/cowtest.c`）

新增用户态测试程序 `code/user/cowtest.c`，使用按页对齐、大小为 4 页（16 KiB）的 `volatile` 全局数组验证：
1. 父进程写入种子 13 后 `fork()`，子进程先校验全部 4 页读出与父进程一致，再仅修改前 3 页（保留第 4 页未写）并退出；父进程 `waitpid` 后校验 4 页仍全为种子 13，验证写入隔离；
2. 子进程退出回收后，父进程重写全部 4 页（其中第 4 页此前未分裂，此时 `ref == 1`），覆盖单引用原地恢复可写路径；
3. 父 → 子 → 孙三级嵌套 `fork`，三方各自写入数组不同位置并 `yield()` 交替调度，校验三方数据互不污染，最终输出 `cowtest pass.` 且 `init_main` 输出 `init check memory pass.`。

![COW 专项测试 cowtest 通过且无内存泄漏](./pic/lab5-c-cowtest-pass.jpg)

#### 4. Dirty COW（CVE-2016-5195）漏洞原理与 uCore 模拟分析

- **Linux Dirty COW 本质**：Dirty COW 是内核内存子系统中的典型 **TOCTOU（检查时与使用时）竞态漏洞**。在 Linux 中，线程 A 通过 `/proc/self/mem` 等路径向只读文件映射写入时，`get_user_pages()` 携带 `FOLL_FORCE | FOLL_WRITE` 触发一次 COW 分裂得到私有可写页，随后重试获取该页；在两次查表之间的无锁窗口内，线程 B 反复执行 `madvise(MADV_DONTNEED)` 丢弃刚刚分裂出的私有页，而内核重试时清除了 `FOLL_WRITE` 标志，导致第二次查表直接取得了底层只读页缓存（Page Cache）的 `struct Page *` 并经内核映射写入，最终篡改了只读文件。
- **在 uCore 中的类比模拟设计与触发条件**：
  虽然 Lab5 尚未引入文件系统页缓存与 `madvise`，可在 uCore 中构造保护绕过及检查后状态变化的类比场景。它们不是 Linux 原漏洞的完整复现：
  1. **内核旁路写（对应丢失 `FOLL_WRITE` 校验）**：若内核向用户地址写数据时（如构造一个存在缺陷的内核写路径），仅通过 `user_mem_check()` 校验了 VMA 的 `VM_WRITE`，随后用 `get_page(mm->pgdir, addr, NULL)` 取得 `struct Page *` 并直接经内核直接映射 `page2kva(page)` 执行 `memcpy`，由于内核直接映射区具有 `PTE_W = 1`，该写入会完全绕过用户页表项 `PTE_W = 0` 的硬件写保护，不触发 `do_pgfault` 而直接污染父子共享的只读物理页（与 Dirty COW 绕过只读保护改写底层共享页本质一致）。
  2. **共享 `mm` 并发缺页竞态（对应无锁 TOCTOU 窗口）**：若两个共享同一 `mm_struct`（通过 `CLONE_VM` 创建）的线程同时操作同一 COW 页面，在 `do_pgfault()` 读出 `page_ref(page)` 与完成 `page_insert()` 之间如果不持有 `lock_mm(mm)`，如果在此窗口显式让出 CPU，或扩展到可抢占内核/多核，另一线程解除映射或修改页表后，旧结果就可能失效。当前单核实验在处理 S 态陷阱时不会仅因时钟中断自动抢占内核，因此不能把这一交错写成已在现有代码中自然发生的事实。
- **uCore 中的防御与解决方案**：
  1. **全程持锁消除竞态**：在 `copy_mm()` 调用 `dup_mmap()` 以及 `do_pgfault()` 校验 VMA、检查 PTE、判断 `page_ref` 与更新页表的全过程持有 `lock_mm(mm)`，串行化这些已使用同一把锁的路径；若增加解除映射、内核直接写或多核支持，所有相关路径也必须遵守同一同步协议，不能认为这两处加锁就解决了全部竞态；
  2. **杜绝内核旁路写**：内核写用户缓冲区（如 `copy_to_user`）始终通过用户虚拟地址访问，由 RISC-V MMU 在 `PTE_W = 0` 时统一触发 `CAUSE_STORE_PAGE_FAULT` 进入 `do_pgfault()` 完成 COW 分裂；若未来引入经 `page2kva` 写物理页的内核路径，必须先完成 COW 再获取实际写入目标。现有 `do_pgfault()` 自己取得 `mm_lock`，该锁不可重入，调用者不能持有同一把锁再次调用它。可拆出仅供持锁方调用的内部处理函数，在同一临界区完成检查、分裂、重新查表与写入；也可先调用公共缺页函数，再加锁重新验证并固定目标页，禁止沿用旧的物理页指针；
  3. **严格区分只读段与 COW 页**：使用独立标志 `PTE_COW` 且双检 `vma->vm_flags & VM_WRITE`，禁止把真正只读段误当成可写 COW 页。

**实测对照验证（`make "DEFS+=-DTEST_DIRTY_COW" qemu`）：**在 `code/kern/mm/vmm.c` 中新增受 `#ifdef TEST_DIRTY_COW` 宏开关控制的 `check_dirty_cow()`（默认构建与 `make grade` 130/130 完全不受影响），在 `va=0x1000000` 构造两组父子 COW 共享页并实测对比：

1. **漏洞对照（`[Dirty COW Demo]`）**：初始父子共享物理页 `pa=0x804bc000`（`ref=2`，内容均为 `"ORIGINAL_SECRET"`）。仅通过 `user_mem_check` 校验 VMA 后直接经 `page2kva` 旁路写入 `"DIRTY_COW_HACKED"`，父子仍指向同一物理页 `0x804bc000`（`ref=2`），父进程读到的内容已被污染为 `"DIRTY_COW_HACKED"`。
2. **修复对照（`[Dirty COW Fix ]`）**：初始父子共享物理页 `pa=0x804c3000`（`ref=2`，内容均为 `"ORIGINAL_SECRET"`）。写前检查 `!(*ptep & PTE_W)` 并强制调用 `do_pgfault(child_mm, CAUSE_STORE_PAGE_FAULT, la)` 完成 COW 分裂后重新查表写入 `"SAFE_CHILD_WRITE"`；写入后父进程保持 `pa=0x804c3000`（`ref=1`，内容 `"ORIGINAL_SECRET"`），子进程分裂至独立物理页 `pa=0x804c8000`（`ref=1`，内容 `"SAFE_CHILD_WRITE"`），隔离成功，随后完整回收全部临时页并输出 `check_dirty_cow() succeeded!` 与 `init check memory pass.`。

![Dirty COW 类比漏洞与修复方案实测对照](./pic/lab5-c-dirty-cow-demo.jpg)

参考：[Dirty COW 说明](https://dirtycow.ninja/)；[Linux 修复后的 `can_follow_write_pte` 与 `FOLL_COW` 检查](https://github.com/torvalds/linux/blob/19be0eaffa3ac7d8eb6784ad9bdbc7d67ed8e619/mm/gup.c#L58)。


### Challenge 2：用户程序的预加载与装载（思考题）

**负责人** 2413497-姚嘉乐

#### 题目

说明该用户程序是何时被预先加载到内存中的？与我们常用操作系统的加载有何区别，原因是什么？

#### 解答

**1. Lab5 的用户程序什么时候进入内存**

以默认运行的 `exit` 为例，构建时 `Makefile` 先按 `tools/user.ld` 将用户程序和用户库链接成独立 ELF `obj/__user_exit.out`。链接 `bin/kernel` 时，`--format=binary` 把这份 ELF 的完整字节作为内核数据嵌入。链接器生成的 `_binary_obj___user_exit_out_start` 和 `_binary_obj___user_exit_out_size` 提供 ELF 的位置和长度。再经 `objcopy` 生成 `bin/ucore.img`。执行 `make qemu` 时，QEMU 的 loader 在开机时把内核镜像放到物理地址 `0x80200000`，所以内嵌 ELF 在进入 `kern_init()` 前就已经随镜像进入内存。

进程的可执行映像在运行时建立。`user_main()` 用 `KERNEL_EXECVE(exit)` 选取内嵌 ELF，把位置和长度传给 `kernel_execve()`。`load_icode()` 按 `PT_LOAD` 建立用户页映射，复制 `p_filesz` 对应的内容，清零直到 `p_memsz`，再准备用户栈和 `e_entry`。最后通过 `sret` 进入 `_start`。因此，题目中的“预先加载”发生在 QEMU 装入内核镜像时，实际映射到用户进程则发生在 `load_icode()` 中。 

**2. 与通用操作系统的区别及原因**

| 对比项 | Lab5 uCore | 以 Linux 为例 |
| --- | --- | --- |
| 程序来源 | 固定的测试 ELF 在构建时嵌入，开机时随内核镜像进入内存。 | 执行 `execve(path, ...)` 时从文件系统取得可执行文件。 |
| 用户页的准备时机 | `load_icode()` 在进入用户态前，为可加载段分配页面、复制内容并清零 BSS。 | 读取 ELF 头并建立文件后备映射。需要的文件页可以在访问时经缺页处理调入，也可以复用已经在页缓存中的内容。 |

Lab5 的启动实验在文件系统机制完成之前运行。所以需要通过内嵌预先编好的测试程序，直接拿到 ELF 内容，集中验证页表、Trap 返回和进程生命周期。而通用操作系统通过文件系统保存与管理程序，安装或更换程序可以独立于内核构建。

## 五、测试与验证

在 WSL Ubuntu 环境下对合入功能模块三与 COW 机制后的代码进行了三组实测：

1. **基础启动与默认用户程序（`make clean && make qemu`）**：物理内存管理器正确输出 `default_pmm_manager`，`check_alloc_page`、`check_pgdir`、`check_boot_pgdir`、`check_vma_struct`、`check_vmm` 全部通过；默认运行的 `exit` 用例在 COW 模式下完成 `fork`、`yield`、`waitpid` 与回收，输出 `exit pass.`、`all user-mode processes have quit.` 和 `init check memory pass.`。

![make qemu 启动与默认 exit 测试通过](./pic/lab5-c-make-qemu-exit.jpg)

2. **COW 专项测试（`make build-cowtest && make qemu`）**：跨 4 页数据共享读、部分页写分裂、单引用恢复可写与三级嵌套 `fork` 全部通过，输出 `cowtest pass.` 及 `init check memory pass.`（见 Challenge 1 第 3 节截图）。

3. **官方评分脚本（`make grade`）与 `forktest` 联调定位**：早期联调通过 12/13 项（123/130），`badsegment`、`divzero`、`softint`、`faultread`、`faultreadkernel`、`hello`、`testbss`、`pgdir`、`yield`、`badarg`、`exit`、`spin` 全部 `OK`；`forktest` 的全部 32 个子进程运行与回收均正常输出 `forktest pass.` 和 `all user-mode processes have quit.`，仅在最后 `proc.c:927` 命中了与 SLOB 缓存扩容冲突的 `assert(nr_free_pages() == free_pages_before)`。该结果保留为问题定位记录，后续修正及最终结果见下文。

![make grade 早期 123/130 实测结果](./pic/lab5-c-make-grade-123.jpg)

![forktest 复现定位到 proc.c:927 SLOB 扩容断言](./pic/lab5-c-forktest-slob-assert.jpg)

最终，提交 `9790138` 将资源检查改为 PMM 空闲字节与 SLOB 可复用字节合计相等，并补齐 `print_ticks()`。复跑官方评分脚本（`make grade`）的截图显示 **13/13 项全部通过，Total Score: 130/130**：

![make grade 最终 130/130](./pic/lab5-make-grade.png)
---

## 六、实验总结与收获

### 对操作系统的理解

#### 实验知识点与 OS 原理的对应

| 原理知识 | Lab5 中的体现 |
| --- | --- |
| 特权级与系统调用 | 用户态代码通过同步异常请求内核服务。硬件负责陷入所需的 CSR 与特权级转换，内核汇编负责保存和恢复通用寄存器。 |
| Trap 现场与调度上下文 | `trapframe` 保存从异常或中断返回需要的状态。进程的 `context` 保存内核线程切换所需的状态，两者分别用于 Trap 返回和调度切换。 |
| 地址空间生命周期 | 切回启动页表后再释放用户页表，`mm` 引用计数用于确定共享地址空间的最后一个使用者。 |
| 进程结束与回收 | `exit` 记录状态并释放地址空间引用，`wait` 负责最终回收。保留僵尸态让父进程可以在子进程结束后读取退出码。 |
| ELF 装载与程序映像 | `load_icode()` 根据 `PT_LOAD` 确定虚拟地址、文件内容长度、内存长度和权限。`p_memsz` 超过 `p_filesz` 的部分在内存中清零，供 BSS 等区域使用。 |
| `exec` 与进程身份 | `do_execve()` 在当前进程中替换用户地址空间、进程名和执行入口。PID 和父子关系随同原 PCB 保留。 |
| 虚拟内存区间与守卫页 | VMA 记录合法的用户地址区间和访问权限，页表落实实际虚实映射。用户栈预留的 256 页中，底部 1 页同时留在 VMA 和页表之外，其余 255 页在装载时映射。 |
| 双栈与首次进入用户态 | `kernel_execve()` 在内核栈顶准备 Trap 帧。`forkrets()` 交给汇编恢复用户 `sp` 和入口，`sret` 根据 `SPP` 进入 U 态。`sscratch` 保存下次从用户态陷入时要用的内核栈顶。 |
| 等待条件与睡眠唤醒 | `do_wait()` 把查找子进程与进入 `WT_CHILD` 放在同一关中断区间。被 `do_exit()` 唤醒后重新检查条件，退出码写回成功后才摘除并释放僵尸子进程。 |
| 物理页引用计数与进程复制 | `copy_range()` 与 `page_insert()` 通过 `struct Page` 的 `ref` 计数管理多进程共享的物理页；只有最后一个映射被 `page_remove_pte()` 撤销且 `ref` 归零时才真正归还分配器。 |
| 写时复制（COW）与缺页异常 | 利用 Sv39 `PTE_SOFT` 定义 `PTE_COW`，`fork()` 时撤掉父子双方 `PTE_W` 并刷 TLB；真正写入触发 `CAUSE_STORE_PAGE_FAULT` 时在 `do_pgfault()` 中区分多引用分裂拷贝与单引用零拷贝恢复，同时兼容 S 态内核写用户栈 COW 页触发的缺页。 |
| 内核小对象分配（SLOB）与页回收 | `kmalloc` 底层的 SLOB 分配器在大并发（如 `forktest` 32 子进程）时会向 `pmm` 申请新物理页扩容，且 `slob_free()` 将释放块保留在内部链表复用而不退还物理页，这解释了为何不能简单用总空闲页数断言小对象释放。 |

#### OS 原理中重要但没有对应上的知识点

本实验用 `need_resched` 和已有调度路径演示重新调度，用 `PF_EXITING` 表达退出请求。多核负载均衡、实时调度策略，以及 POSIX 信号的屏蔽、挂起与递送还需要额外机制。在虚拟内存方面，本实验实现了匿名页的写时复制，但现代操作系统中的**文件后备按需分页（Demand Paging）、页面换出（Swap）以及多核 CPU 修改共享页表时的跨核 TLB Shootdown（IPI）**尚未覆盖。

### AI 协作开发的经验

提示词中先写明输入来自哪份 Trap 帧，返回值写回哪个寄存器，再写进程状态和资源回收的边界，能够直接与源码和课程测试对照。遇到编辑器诊断时，我以实际编译日志核对，使用强制重编译确认工具链确实处理了修改后的文件。特权级切换与退出后的回收还需要看运行证据。

在功能模块三与 COW 开发中，先用四段式提示词严格限定可修改文件范围和 `[RELY]` 依赖后，无上下文 AI 在动手修改前主动发现了两处真实框架冲突（`default_pmm.h` 的 `extern free_area` 链接冲突以及官方框架 `exit_range()` 的 Sv39 中间级页目录回收缺陷），先暂停请求确认而非盲目强改，避免了隐藏的编译报错与内存泄漏；随后结合 WSL 真实输出排查 `forktest`，将问题定位到 SLOB 缓存与早期 `proc.c:927` 断言的交互细节，后续保留资源检查并修正统计口径，而不是删除断言，验证了“严格边界 Spec + 实验者实测闭环”的高效性。

---

