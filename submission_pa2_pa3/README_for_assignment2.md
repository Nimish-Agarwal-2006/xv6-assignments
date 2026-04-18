# 🚀 xv6-riscv MLFQ Scheduler

> A custom Multi-Level Feedback Queue (MLFQ) scheduler for the xv6 operating system. It replaces the default round-robin scheduler to dynamically adjust process priorities, maintain high responsiveness for interactive I/O-bound tasks, and efficiently manage CPU-heavy background processes across multiple cores.

---

## 📑 Table of Contents

1. [Core Features](#-core-features)
2. [Implemented System Calls](#-implemented-system-calls)
3. [Scheduler Design & Decisions](#-scheduler-design--decisions)
4. [Technical Implementation & Locking](#-technical-implementation--locking)
5. [AI Collaboration & Acknowledgments](#-ai-collaboration--acknowledgments)
6. [Experimentation]
(#-experimentation)
6. [Usage Guide](#-usage-guide)

---

## ✨ Core Features

* **Dynamic Queue Levels:** Implements `NQUEUE` distinct priority queues, with Queue 0 being the highest priority.
* **Exponential Time Slices:** Time slices scale exponentially as priority drops (Queue 0: 2 ticks, Queue 1: 4 ticks, Queue 2: 8 ticks, etc.). 
* **Interactive Task Protection (Syscall Heuristic):** Tracks the number of system calls a process makes during its time slice. If it is highly interactive (making more syscalls than ticks used), it avoids demotion.
* **Strict Priority Preemption:** On every timer tick, the system checks if higher-priority queues have runnable processes. If so, the current lower-priority process is immediately preempted.
* **Anti-Starvation (Priority Boost):** Every 128 global ticks, CPU 0 clears all queues and bumps all active, runnable processes back up to the highest priority queue (Level 0) to ensure CPU-bound processes don't starve everyone else.

---

## 🛠 Implemented System Calls

### 1. `getmlfqinfo(int pid, uint64 info_ptr)`
Fetches detailed scheduler diagnostics for a specific process.
* **Returns:** The process's current queue `level`, total `times_scheduled`, total system calls made (`total_syscalls`), and an array tracking the exact number of ticks it spent executing at each queue level (`ticks[NQUEUE]`).

### 2. Process Lineage & Diagnostics
* **`getppid()`:** Returns the PID of the calling process's parent (or -1 if the parent is dead/init).
* **`getnumchild()`:** Returns the number of active, non-zombie children a process currently has.
* **`getchildsyscount(int pid)`:** Retrieves the total number of system calls made by a specific child process (`p->no_of_syscall`), useful for heuristic profiling.

---

## 🧠 Scheduler Design & Decisions

### 1. Scaling Time Limits
By doubling the time limits at each level (`ticks_max[i] = ticks_max[i-1] * 2`), the scheduler achieves a balance:
* **High Priority (Queue 0):** Very short time slices (2 ticks) to guarantee fast context switching for UI or I/O.
* **Low Priority:** Long time slices to allow heavy mathematical or background computations to run efficiently without trashing the CPU cache with constant context switches.

### 2. Protecting I/O Bound Processes
In `event_tick()`, the scheduler calculates `diff_syscount` (the number of system calls made since the last tick check). 
* **The Rule:** If a process exhausts its time slice, it is normally demoted (`p->qlevel++`). However, if `diff_syscount >= ptick` (meaning it made at least as many syscalls as the ticks it consumed), it is recognized as an interactive/I/O-heavy process and gets to keep its current priority level.

### 3. Fair Priority Resets & Yielding
* **The 128-Tick Reset:** Handled safely by CPU 0, every 128 ticks, all `RUNNABLE` processes (excluding `ZOMBIE`, `UNUSED`, and `SLEEPING` states) are flushed from their queues, have their tick counters reset (`p->pticks = 0`), and are pushed back into Queue 0.
* **Higher Priority Yielding:** Even if a process hasn't used up its time slice, `event_tick` scans all queues above it. If a higher-priority task wakes up, the current process gracefully yields the CPU.

---

## 🔒 Technical Implementation & Locking

Handling MLFQ on a multi-core (SMP) architecture requires careful concurrency management to prevent deadlocks and kernel panics:

1. **Per-Queue Locking:** Instead of a single massive scheduler lock, each queue in `mlfq[NQUEUE]` has its own spinlock (`q->lock`). This allows different CPUs to pop processes from different queues simultaneously without bottlenecking each other.
2. **Safe Tick Reading:** The global `ticks` variable is safely read by acquiring and immediately releasing `tickslock` before making scheduling decisions, ensuring the time read is accurate without holding the lock during the entire scheduling loop.
3. **Lock Ordering Discipline:** * When boosting priorities or moving processes, the scheduler carefully acquires process locks (`p->lock`) *before* acquiring the destination queue lock (`mlfq[0].lock`). 
   * Process locks are released immediately before attempting context switches (`swtch`), respecting xv6's strict lock-holding rules during traps.

---

## Experimental Analysis

We ran heavy tests using a custom program (`p2_test`) with 32 processes running at the same time on 8 cores. 

### 1. Checking Priority Drops
We watched heavy, CPU-hogging programs (like PID 22) drop through the queues over time.
* **Result:** It spent exactly 8, 12, and 24 ticks in the top three levels. 
* **Why this is good:** Because the limits are 2, 4, and 8 ticks, the math perfectly proves that it hit its limit and dropped down exactly as planned before the test ended.

### 2. Checking Interactive Programs
We ran one interactive process alongside 31 heavy CPU hogs.
* **Result:** It stayed at Priority Level 0 the entire time.
* **Why this is good:** The system realized it was an interactive program. Even with 31 other tasks fighting for CPU time, the interactive program stayed perfectly fast and responsive.

### 3. Checking the 128-Tick Reset
* **Result:** Heavy CPU hogs showed they spent more than 2 total ticks at Level 0.
* **Why this is good:** A heavy task is supposed to be kicked out of Level 0 after just 2 ticks. Seeing a higher number proves that our global 128-tick reset successfully bumped them back up to the top later on.

### 4. Stress Test Success
We rapidly created and killed 32 processes over and over.
* **Result:** The system never crashed or froze. The locking rules we created are stable.

---


## 🤖 AI Collaboration & Acknowledgments

During the development of this MLFQ implementation, I used Google's Gemini AI as a sounding board and debugging assistant. 
* **Debugging Concurrency:** Gemini helped identify why the scheduler was panicking on multi-core execution, pointing out the need to release `p->lock` appropriately before acquiring queue locks during the 128-tick boost phase.
* **Structuring Diagnostics:** Assisted in formatting the `struct mlfqinfo` data copying logic (`copyout`) to safely transfer kernel data to user space without page faults.
* **Documentation:** Helped structure and format this README for clarity.

*Note: The core queue arrays, scaling time limit logic, and the custom syscall heuristic logic were entirely my own implementation.*

---

## 💻 Usage Guide

### Compilation & Execution
To compile the kernel and boot into the QEMU emulator with multiple cores:

```bash
make clean
make qemu CPUS=4