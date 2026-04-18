# PA3: Virtual Memory & Paging in xv6
# Author
Nimish Agarwal(cs24btech11044)
## Overview
This project implements a robust Virtual Memory management system for the xv6-riscv operating system. It introduces a global frametable to track physical memory frames, a Clock algorithm for page replacement, and a functional swap space to allow the system to overcommit memory. 

To prioritize performance and stability, the swap space is implemented as an in-memory "RAM disk" housed in the kernel's `.bss` section, bypassing the complexity and latency of the Virtio disk driver while maintaining the exact architectural flow of a standard paging system.

My variable names might not match with the names given in the assignment.
like instead of pages_swapped_in and pages_swapped_out, i use pages_swap_in and pages_swap_out
---

## 1. Design Decisions

### The Global Frametable
Instead of using disjointed linked lists, the system uses a single, contiguous global structure (`frametable`) containing an array of frames (`frametable.f`) of size `NFRAMES`. 
* **Why:** This mimics modern Linux frame tables. It provides O(1) lookups to translate physical addresses to metadata and keeps all page state (ownership, reference bits, virtual addresses, and usage status) centrally locked via `frametable.lock`.

### In-Memory Swap Space (RAM Disk)
The swap space is implemented as a 256-slot global array (`char swap_space[MAX_SP][PGSIZE]`), yielding 1MB of swap capacity. 
* **Why:** By letting the C compiler place this massive array in the uninitialized data section (`.bss`), the kernel naturally shifts its free memory boundary upward. This provides an instantly accessible, concurrent-safe testing ground for swapping logic without dealing with hard drive I/O bottlenecks or complex Virtio drivers. A spinlock-protected bitmap (`swap_mask`) manages free/used slots.

---

## 2. Implementation & Approach

### A. Memory Allocation & Tracking
Whenever a user process requests memory (via `uvmalloc`, `uvmcopy`, or page faults), a physical page is allocated using `kalloc()`. If `kalloc()` returns `0` (OOM), the system immediately invokes `evict_page()` to free up space.
Once a page is acquired, it is registered in the `frametable`, storing:
* `is_used`: Status of the frame.
* `p`: Pointer to the owning process.
* `va`: The virtual address mapped to it.
* `rb`: The Reference Bit (initialized to 1), used by the Clock algorithm.

### B. Page Eviction (The Clock Algorithm)
When memory is full, `evict_page()` is called. It uses a clock hand (`frametable.clock_p`) to sweep through the frame array up to 2 times.
1. **Pass 0 & 1:** It looks for a page with a reference bit (`rb`) of `0`. If it finds a page with `rb == 1`, it gives it a "second chance" by setting it to `0` and moving on.
2. **Priority Tie-Breaker:** If multiple `rb == 0` candidates are found, the algorithm checks the process's queue level (`f->p->qlevel`) to prioritize evicting pages belonging to lower-priority processes.
3. **Swapping Out:** A free swap index is allocated (`alloc_swap_index`), and the chosen victim's 4096 bytes are copied into the `swap_space` array using `memmove`. 
4. **PTE Modification:** The victim's Page Table Entry (PTE) is modified:
   * `PTE_V` (Valid) is cleared.
   * `PTE_S` (Swap) is set.
   * The index of the swap slot is stored in the upper bits of the PTE (`swp_idx << 10`).

### C. Page Faults & Retrieval
When a process tries to access an evicted page, the CPU raises a page fault, routing to `vmfault()`.
1. The handler walks the page table and checks if the `PTE_S` bit is set.
2. If so, it extracts the swap index (`pte >> 10`).
3. It allocates a new physical frame (triggering `evict_page` if necessary).
4. It copies the data back from `swap_space[swap_index]` into the new physical frame.
5. The `PTE_S` bit is cleared, `PTE_V` is set, the swap slot is freed (`free_swap_index`), and the process resumes execution seamlessly.

---

## 3. Handling Edge Cases & Concurrency

* **Multi-Core Concurrency Guard:** Inside the clock sweep, the algorithm explicitly checks if a page's owning process is currently `RUNNING` on another CPU (`f->p->state == RUNNING && f->p != myproc()`). If so, it skips it to prevent kernel panics caused by ripping out memory while another core is actively executing instructions on it.
* **Process Death Cleanup (`uvmunmap`):** When a process exits or shrinks, `uvmunmap` cleans up PTEs. If it encounters a PTE with `PTE_S` set, it shifts the bits to extract the swap index and directly calls `free_swap_index(swap_index)`, preventing swap space from leaking after a process dies.
* **Forking (`uvmcopy`):** When a process forks, `uvmcopy` gracefully handles swapped-out pages. If it detects `PTE_S` in the parent, it allocates a *new* physical frame for the child and uses `memmove` to copy the data directly from the parent's swap slot (`get_swap_addr`) into the child's new RAM frame, ensuring the child starts with valid memory without disturbing the parent's swap state.

---

## 4. Validation

To comprehensively validate the memory and swap subsystems, a dedicated memory stress-test user program was utilized. 

### What the Test Does
## 4. Validation & Test Cases

To comprehensively validate the memory and swap subsystems, a suite of dedicated user-space stress tests was implemented. These tests aggressively target specific edge cases in the paging architecture to ensure data integrity, prevent deadlocks, and verify lazy allocation.

### A. Core Stress & Integrity Test (`test_1.c`)
**What it does:** Two processes run concurrently, using `sbrk` to request massive amounts of memory beyond the system's physical frame limit. They write a specific byte pattern to every page, read it back to verify, overwrite it with a new pattern, and verify again.
* **What it checks:** * General concurrency and memory exhaustion.
  * Basic Swap-Out and Swap-In functionality.
  * Dirty Page integrity (ensuring pages that are swapped in, modified, and swapped back out do not lose their new data).
* **How the system handles it:** When memory is exhausted, `evict_page()` triggers the Clock algorithm to sweep the `frametable`. It selects a victim page, moves its contents into the in-memory RAM disk (`swap_space[MAX_SP][PGSIZE]`), and updates the PTE to `PTE_S` (Swap). When the test reads the data back, `vmfault()` identifies the `PTE_S` bit, extracts the swap index, allocates a new physical frame, and copies the data back from the `.bss` swap array before resuming the process.

### B. Lazy Allocation & Deallocation Test (`test_2.c`)
**What it does:** The process requests a large chunk of memory using `sbrk`, checks that no physical pages were actually allocated, touches the memory to force allocation, and then uses a negative `sbrk` value to shrink the process size.
* **What it checks:** * Verifies that `sbrk` behaves lazily and does not immediately exhaust physical memory.
  * Verifies that freeing memory successfully cleans up swap space and doesn't leak memory.
* **How the system handles it:** * **Lazy Allocation:** `sys_sbrk` only increments the process's size (`p->sz`). Physical memory is only allocated when the test tries to write to the array, triggering a trap. `vmfault()` catches this, sees the unmapped valid address, and calls `kalloc()` to provide a zeroed physical frame on-demand.
  * **Deallocation:** When negative `sbrk` is called, it routes to `uvmdealloc` and `uvmunmap`. The `uvmunmap` loop checks every PTE. If it finds a page currently in swap (`*pte & PTE_S`), it safely extracts the index and directly calls `free_swap_index(swap_index)` so the RAM disk doesn't leak slots after memory is released.

### C. Swap & Fork Inheritance Test (`test_3.c`)
**What it does:** A parent process allocates and fills enough memory to force older pages into the swap space. While pages are actively swapped out, the parent calls `fork()`. Both parent and child then verify their memory contents.
* **What it checks:** * Ensures that a child process correctly inherits memory that doesn't currently exist in physical RAM.
  * Verifies that the child does not corrupt the parent's swap space.
* **How the system handles it:** Inside `kfork()` (in `proc.c`), when the kernel copies memory from the parent to the child, it explicitly checks for `PTE_S`. If the parent's page is swapped out, the kernel does *not* force the parent to page it back in. Instead, it allocates a brand-new physical frame for the child, directly `memmove`s the data from the parent's swap slot (`get_swap_addr`) into the child's new frame, and maps it into the child's page table as a valid `PTE_V` physical page. 

### D. System Thrashing Reliability Test (`test_4.c`)
**What it does:** A process allocates a memory block significantly larger than physical RAM (but within the `MAX_SP` limit of 256 slots) and loops over it repeatedly, performing read/write operations across multiple passes.
* **What it checks:** * System stability under extreme, continuous memory pressure ("thrashing").
  * Frametable locking reliability and deadlock prevention.
* **How the system handles it:** The system survives this by relying on the efficiency of the Clock algorithm and the centralized `frametable.lock`. By checking `f->p->state == RUNNING && f->p != myproc()` inside `evict_page()`, the kernel avoids ripping out memory actively being used by another CPU. The fast, in-memory nature of the `.bss` swap space allows the kernel to rapidly execute `alloc_swap_index` and `free_swap_index` thousands of times a second without the I/O bottleneck of a Virtio disk driver, keeping the system responsive even when thrashing.

### What is Tested & Why
This approach forcefully exercises every layer of the paging architecture:
* **Concurrency & Memory Exhaustion:** By forking, two processes simultaneously demand memory. This guarantees that `NFRAMES` is quickly exhausted, forcing the OS to heavily rely on the Clock algorithm (`evict_page`) under multi-core pressure.
* **Lazy Allocation & Swap Out:** The initial write pass forces page faults. Because physical memory is exhausted, the kernel is successfully forced to evict older pages to the `swap_space` RAM disk to make room for new ones.
* **Swap In & Data Integrity:** The read passes force swapped-out pages back into RAM. Checking the exact byte values proves that the system's `memmove` correctly wrote to and restored data from the `.bss` swap arrays without corruption.
* **Re-swapping (Dirty Page) Integrity:** Overwriting the arrays with new data and reading them back is critical. It proves that when a page is swapped in, modified, and swapped *back out* again, the system successfully writes the updated dirty data to swap instead of leaving stale bytes.
* **Metrics Validation:** Validating the statistical output proves that the kernel's internal accounting accurately reflects the underlying memory mechanics handled in `vm.c` and `proc.c`.

---

## 5. How to Run

1. Ensure you have the RISC-V toolchain installed.
2. Navigate to the xv6 directory in your terminal.
3. Compile and boot the OS via QEMU:
   ```bash
   make clean
   make qemu