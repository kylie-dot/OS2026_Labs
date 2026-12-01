# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab X: [实验名称] |
| **小组成员** | 学号1-姓名1、学号2-姓名2、学号3-姓名3 |
| **完成日期** | YYYY-MM-DD |

### 小组分工

练习如何分工？

| 成员 | 负责的练习/模块 |
|------|----------------|
| 学号1-姓名1 | [练习或模块名称] |
| 学号2-姓名2 | [练习或模块名称] |
| 学号3-姓名3 | [练习或模块名称] |

实验报告如何分工？

---

## 一、实验目的

<!-- 说明本次实验的主要目标和预期成果 -->

本实验的主要目的是：

1. [目的1：例如，理解用户态进程如何通过系统调用进入内核]
2. [目的2：例如，掌握进程创建、执行、退出的完整生命周期]
3. [目的3：例如，学习使用 AI 辅助开发操作系统核心功能]

---

## 二、实验环境

你们使用的 AI 工具

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|------|------------|---------|------|
| 学号1-姓名1 | [例如：Cline（VS Code插件） / Claude Code（终端 Agent） / DeepSeek Harness等] | [例如：Claude Sonnet 4.5 / GPT-5.5 / DeepSeek-V4-Flash等] | [可选：特殊配置等] |
| 学号2-姓名2 | | | |
| 学号3-姓名3 | | | |

**说明：**
- **AI 编程工具**：指具体使用的终端工具、编辑器插件、桌面应用或浏览器界面
- **底层模型**：指该工具使用的大语言模型及版本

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

本模块同时补充九个静态包装函数，分别对应 `exit`、`fork`、`wait`、`exec`、`yield`、`kill`、`getpid`、`putc` 和 `pgdir`。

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

**退出与等待。** `do_wait()` 在关中断状态下查找子进程，并在子进程仍运行时将当前进程设为 `WT_CHILD` 等待，避免在检查和睡眠之间漏掉退出通知。找到僵尸子进程后，先写回退出码，再解除哈希表及进程树登记，最后释放内核栈和 PCB。非法的写回地址被拒绝时，保留子进程供再次等待。`init_main()` 回收所有子进程后核对空闲页数与内核分配量，并继续调度。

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

使用这版提示词完成实现后，验证后确认实现正确，没有出现问题。之后额外修改了一处约定：原先只预先映射4页的用户栈空间，现在改成直接映射255页，保留一页作为守卫页。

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
| 审查和复编译 | 新代码包含 `do_exit()`、`do_yield()`、`do_kill()`，并标记学号 2410690。 | 执行 `git diff --check` 并强制编译 `proc.o`，两项通过。进程回收与终止后的等待仍待整机验证。 |


### 分支任务：双 GDB 跟踪系统调用

**负责人：** 2410690-王睿瑜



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

<!-- 根据该实验的具体情况，提供完整的测试运行截图，应包含：
- 编译及运行成功的输出（make qemu），可能有多个
- 测试通过的结果（make grade），只有一个
-->

**测试截图：**

![测试结果截图](./images/test_result.png)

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

#### OS 原理中重要但没有对应上的知识点

本实验用 `need_resched` 和已有调度路径演示重新调度，用 `PF_EXITING` 表达退出请求。多核负载均衡、实时调度策略，以及 POSIX 信号的屏蔽、挂起与递送还需要额外机制。

### AI 协作开发的经验

提示词中先写明输入来自哪份 Trap 帧，返回值写回哪个寄存器，再写进程状态和资源回收的边界，能够直接与源码和课程测试对照。遇到编辑器诊断时，我以实际编译日志核对，使用强制重编译确认工具链确实处理了修改后的文件。特权级切换与退出后的回收还需要看运行证据。

---

