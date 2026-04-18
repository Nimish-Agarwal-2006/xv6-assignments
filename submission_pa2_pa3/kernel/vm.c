#include "param.h"
#include "types.h"
#include "memlayout.h"
#include "elf.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#define NFRAMES ((PHYSTOP-KERNBASE)/PGSIZE)
#define SWAP_SIZE (4096*256)   // 16 MB swap space
#define MAX_SP (SWAP_SIZE / PGSIZE)    // 4096 swap slots
#define SWAP_BASE PHYSTOP

uint8 swap_mask[MAX_SP];
struct spinlock swap_l;
char swap_space[MAX_SP][PGSIZE];
struct spinlock swap_lock;
/*
 * the kernel's page table.
 */
// struct frame that stores if it is used, the process that owns it, the virtual address and the reference bit used by the clock algorithm.
struct frame 
{
  uint8 is_used;
  struct proc* p;
  uint64 va;
  uint8 rb;
};
//frametable is an array of frames including a lock for concurrency handling and clock_p storing the clock pointer position
struct frametable_t{
  struct frame f[NFRAMES];
  struct spinlock lock;
  int clock_p;
}frametable;

pagetable_t kernel_pagetable;

extern char etext[];  // kernel.ld sets this to end of kernel code.

extern char trampoline[]; // trampoline.S

void swap_init(void) {
  initlock(&swap_lock, "swap_lock");
  
  acquire(&swap_lock);
  for(int i = 0; i < MAX_SP; i++) {
    swap_mask[i] = 0;
  }
  release(&swap_lock);
  
  printf("Swap space initialized: %d slots available.\n", MAX_SP);
}


// this function converts the virtual address to physical address
// Returns the physical address of a specific swap slot
void* get_swap_addr(int index) {
  if(index < 0 || index >= MAX_SP) {
    panic("get_swap_addr: invalid index");
  }
  // swap_space[index] acts as a pointer to the start of that row
  return (void*)swap_space[index]; 
}
// find a free index , if found return 1 else -1
// Finds the first empty slot in the swap space
// Returns the index (0 to 4095), or -1 if completely full
int alloc_swap_index(void) {
  acquire(&swap_lock);
  for(int i = 0; i < MAX_SP; i++) {
    if(swap_mask[i] == 0) {
      swap_mask[i] = 1; // Mark as used
      release(&swap_lock);
      return i;
    }
  }
  release(&swap_lock);
  return -1; // Out of swap space
}

// Frees a slot in the swap space
void free_swap_index(int index) {
  if(index < 0 || index >= MAX_SP) {
    panic("free_swap_index: invalid index");
  }
  
  acquire(&swap_lock);
  swap_mask[index] = 0; // Mark as free
  release(&swap_lock);
}


uint64 evict_page(void) {
  int victim_idx = -1;
  int lowest_priority_seen = -1; //higher qlevel means lower priority, so -1 is base case

  acquire(&frametable.lock);

  // The Clock Sweep: Maximum 2 passes. 
  // Pass 0: Find an unreferenced page (rb == 0), clear referenced pages (rb = 1 -> 0).
  // Pass 1: If Pass 0 found nothing, all bits are now 0, so we are guaranteed to find a victim.
  for (int sweep = 0; sweep < 2; sweep++) {
    for (int i = 0; i < NFRAMES; i++) {
      
      int curr_idx = frametable.clock_p;
      struct frame *f = &frametable.f[curr_idx];

      frametable.clock_p = (frametable.clock_p + 1) % NFRAMES;

      // Skip empty frames or kernel frames
      if (!f->is_used || f->p == 0) continue;

      // Concurrency guard: Do not evict memory of a process running on another CPU
      if (f->p->state == RUNNING && f->p != myproc()) continue;

      // Clock Algorithm logic
      if (f->rb == 1) {
        f->rb = 0; // Give this page a second chance
      } else {
        // We found a candidate (rb == 0). Now check if it's the best victim (lowest priority).
        if (victim_idx == -1 || f->p->qlevel > lowest_priority_seen) {
          victim_idx = curr_idx;
          lowest_priority_seen = f->p->qlevel;
        }
      }
    }
    
    // If we found at least one victim in this sweep, we can stop searching.
    if (victim_idx != -1) {
      break; 
    }
  }

  // Panic if memory is completely deadlocked
  if (victim_idx == -1) {
    panic("evict_page: out of memory, no evictable pages found");
  }

  // Evict the chosen victim to Swap
  struct frame *victim = &frametable.f[victim_idx];
  struct proc *p = victim->p;
  uint64 va = victim->va;

  pte_t *pte = walk(p->pagetable, va, 0);
  if (pte == 0 || (*pte & PTE_V) == 0) {
    panic("evict_page: victim PTE is invalid");
  }

  uint64 pa = PTE2PA(*pte);

  // Get a slot in the in-memory swap space
  int swp_idx = alloc_swap_index();
  if (swp_idx < 0) {
    panic("evict_page: swap space is entirely full (OOM)");
  }

  // Copy the physical page to the swap array
  acquire(&swap_l);
  memmove(get_swap_addr(swp_idx), (void*)pa, PGSIZE);
  release(&swap_l);

  // Update Page Table and Process Stats
  
  uint flags = PTE_FLAGS(*pte);
  // Store the swap index in the upper bits, turn off Valid bit, turn on Swap bit
  *pte = (swp_idx << 10) | (flags & ~PTE_V) | PTE_S;
  
  sfence_vma();

  p->page_evicted++;
  p->page_swap_out++;
  p->resident_pages--;

  // Free the frame table entry
  victim->is_used = 0;
  victim->p = 0;
  victim->va = 0;
  
  release(&frametable.lock);
  
  return pa; // Return the newly freed physical address
}



// Make a direct-map page table for the kernel.
pagetable_t
kvmmake(void)
{
  pagetable_t kpgtbl;

  kpgtbl = (pagetable_t) kalloc();
  memset(kpgtbl, 0, PGSIZE);

  // uart registers
  kvmmap(kpgtbl, UART0, UART0, PGSIZE, PTE_R | PTE_W);

  // virtio mmio disk interface
  kvmmap(kpgtbl, VIRTIO0, VIRTIO0, PGSIZE, PTE_R | PTE_W);

  // PLIC
  kvmmap(kpgtbl, PLIC, PLIC, 0x4000000, PTE_R | PTE_W);

  // map kernel text executable and read-only.
  kvmmap(kpgtbl, KERNBASE, KERNBASE, (uint64)etext-KERNBASE, PTE_R | PTE_X);

  // map kernel data and the physical RAM we'll make use of.
  kvmmap(kpgtbl, (uint64)etext, (uint64)etext, PHYSTOP-(uint64)etext, PTE_R | PTE_W);

  kvmmap(kpgtbl, SWAP_BASE, SWAP_BASE, MAX_SP * PGSIZE, PTE_R | PTE_W);
  // map the trampoline for trap entry/exit to
  // the highest virtual address in the kernel.
  kvmmap(kpgtbl, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);

  // allocate and map a kernel stack for each process.
  proc_mapstacks(kpgtbl);
  
  return kpgtbl;
}

// add a mapping to the kernel page table.
// only used when booting.
// does not flush TLB or enable paging.
void
kvmmap(pagetable_t kpgtbl, uint64 va, uint64 pa, uint64 sz, int perm)
{
  if(mappages(kpgtbl, va, sz, pa, perm) != 0)
    panic("kvmmap");
}

// Initialize the kernel_pagetable, shared by all CPUs.
void
kvminit(void)
{
  kernel_pagetable = kvmmake();
}

// Switch the current CPU's h/w page table register to
// the kernel's page table, and enable paging.
void
kvminithart()
{
  // wait for any previous writes to the page table memory to finish.
  sfence_vma();

  w_satp(MAKE_SATP(kernel_pagetable));

  // flush stale entries from the TLB.
  sfence_vma();
}

// Return the address of the PTE in page table pagetable
// that corresponds to virtual address va.  If alloc!=0,
// create any required page-table pages.
//
// The risc-v Sv39 scheme has three levels of page-table
// pages. A page-table page contains 512 64-bit PTEs.
// A 64-bit virtual address is split into five fields:
//   39..63 -- must be zero.
//   30..38 -- 9 bits of level-2 index.
//   21..29 -- 9 bits of level-1 index.
//   12..20 -- 9 bits of level-0 index.
//    0..11 -- 12 bits of byte offset within the page.
pte_t *
walk(pagetable_t pagetable, uint64 va, int alloc)
{
  if(va >= MAXVA)
    panic("walk");

  for(int level = 2; level > 0; level--) {
    pte_t *pte = &pagetable[PX(level, va)];
    if(*pte & PTE_V) {
      pagetable = (pagetable_t)PTE2PA(*pte);
    } else {
      if(!alloc || (pagetable = (pde_t*)kalloc()) == 0)
        return 0;
      memset(pagetable, 0, PGSIZE);
      *pte = PA2PTE(pagetable) | PTE_V;
    }
  }
  return &pagetable[PX(0, va)];
}

// Look up a virtual address, return the physical address,
// or 0 if not mapped.
// Can only be used to look up user pages.
uint64
walkaddr(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  uint64 pa;

  if(va >= MAXVA)
    return 0;

  pte = walk(pagetable, va, 0);
  if(pte == 0)
    return 0;
  if((*pte & PTE_V) == 0)
    return 0;
  if((*pte & PTE_U) == 0)
    return 0;
  pa = PTE2PA(*pte);
  return pa;
}

// Create PTEs for virtual addresses starting at va that refer to
// physical addresses starting at pa.
// va and size MUST be page-aligned.
// Returns 0 on success, -1 if walk() couldn't
// allocate a needed page-table page.
int
mappages(pagetable_t pagetable, uint64 va, uint64 size, uint64 pa, int perm)
{
  uint64 a, last;
  pte_t *pte;

  if((va % PGSIZE) != 0)
    panic("mappages: va not aligned");

  if((size % PGSIZE) != 0)
    panic("mappages: size not aligned");

  if(size == 0)
    panic("mappages: size");
  
  a = va;
  last = va + size - PGSIZE;
  for(;;){
    if((pte = walk(pagetable, a, 1)) == 0)
      return -1;
    if(*pte & PTE_V)
      panic("mappages: remap");
    *pte = PA2PTE(pa) | perm | PTE_V;
    if(a == last)
      break;
    a += PGSIZE;
    pa += PGSIZE;
  }
  return 0;
}

// create an empty user page table.
// returns 0 if out of memory.
pagetable_t
uvmcreate()
{
  pagetable_t pagetable;
  pagetable = (pagetable_t) kalloc();
  if(pagetable == 0)
    return 0;
  memset(pagetable, 0, PGSIZE);
  return pagetable;
}

// Remove npages of mappings starting from va. va must be
// page-aligned. It's OK if the mappings don't exist.
// Optionally free the physical memory.
void
uvmunmap(pagetable_t pagetable, uint64 va, uint64 npages, int do_free)
{
  uint64 a;
  pte_t *pte;

  if((va % PGSIZE) != 0)
    panic("uvmunmap: not aligned");

  for(a = va; a < va + npages*PGSIZE; a += PGSIZE){
    if((pte = walk(pagetable, a, 0)) == 0) // leaf page table entry allocated?
      continue;   
    if((*pte & PTE_V) == 0)  // has physical page been allocated?
      {
        if(*pte & PTE_S)
        {
          int swap_index= (*pte)>>10;
          free_swap_index(swap_index);
          *pte=0;
        }
        continue;
      }
    if(do_free){
      uint64 pa = PTE2PA(*pte);
      kfree((void*)pa);
    }
    *pte = 0;
  }
}

// Allocate PTEs and physical memory to grow a process from oldsz to
// newsz, which need not be page aligned.  Returns new size or 0 on error.
uint64
uvmalloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz, int xperm)
{
  char *mem;
  uint64 a;

  if(newsz < oldsz)
    return oldsz;

  oldsz = PGROUNDUP(oldsz);
  for(a = oldsz; a < newsz; a += PGSIZE){
    mem = kalloc();
    if(mem==0)
    mem=(char*)evict_page();
    if(mem == 0){
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    memset(mem, 0, PGSIZE);
    if(mappages(pagetable, a, PGSIZE, (uint64)mem, PTE_R|PTE_U|xperm) != 0){
      kfree(mem);
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    acquire (&frametable.lock);
    struct frame *f= &frametable.f[((uint64)mem- KERNBASE)/PGSIZE];
    f->is_used=1;
    f->p=myproc();
    f->va=a;
    f->rb=1;
    release(&frametable.lock);
    myproc()->resident_pages++;
  }
  return newsz;
}

// Deallocate user pages to bring the process size from oldsz to
// newsz.  oldsz and newsz need not be page-aligned, nor does newsz
// need to be less than oldsz.  oldsz can be larger than the actual
// process size.  Returns the new process size.
uint64
uvmdealloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz)
{
  if(newsz >= oldsz)
    return oldsz;

  if(PGROUNDUP(newsz) < PGROUNDUP(oldsz)){
    int npages = (PGROUNDUP(oldsz) - PGROUNDUP(newsz)) / PGSIZE;
    uvmunmap(pagetable, PGROUNDUP(newsz), npages, 1);
  }

  return newsz;
}

// Recursively free page-table pages.
// All leaf mappings must already have been removed.
void
freewalk(pagetable_t pagetable)
{
  // there are 2^9 = 512 PTEs in a page table.
  for(int i = 0; i < 512; i++){
    pte_t pte = pagetable[i];
    if((pte & PTE_V) && (pte & (PTE_R|PTE_W|PTE_X)) == 0){
      // this PTE points to a lower-level page table.
      uint64 child = PTE2PA(pte);
      freewalk((pagetable_t)child);
      pagetable[i] = 0;
    } else if(pte & PTE_V){
      panic("freewalk: leaf");
    }
  }
  kfree((void*)pagetable);
}

// Free user memory pages,
// then free page-table pages.
void
uvmfree(pagetable_t pagetable, uint64 sz)
{
  if(sz > 0)
    uvmunmap(pagetable, 0, PGROUNDUP(sz)/PGSIZE, 1);
  freewalk(pagetable);
}

// Given a parent process's page table, copy
// its memory into a child's page table.
// Copies both the page table and the
// physical memory.
// returns 0 on success, -1 on failure.
// frees any allocated pages on failure.
int
uvmcopy(pagetable_t old, pagetable_t new, uint64 sz, struct proc* np)
{
  pte_t *pte;
  uint64 pa, i;
  uint flags;
  uint64 mem;

  for(i = 0; i < sz; i += PGSIZE){
    if((pte = walk(old, i, 0)) == 0)
      continue;
    
    if((*pte & PTE_V)) {
      pa = PTE2PA(*pte);
      flags = PTE_FLAGS(*pte);
      mem = (uint64)kalloc();
      if(mem == 0){
        mem = evict_page();
        if(mem == 0)
          goto err;
      }
      
      memmove((void*)mem, (char*)pa, PGSIZE);
      
      if(mappages(new, i, PGSIZE, (uint64)mem, flags) != 0){
        kfree((void*)mem);
        goto err;
      }

      acquire(&frametable.lock);
      struct frame *f = &frametable.f[((uint64)mem - KERNBASE) / PGSIZE];
      f->is_used = 1;
      f->p = np;
      f->va = i;
      f->rb = 1;
      release(&frametable.lock);
      np->resident_pages++;
    } 

    else if((*pte & PTE_S)) {
      int swap_index = (*pte) >> 10;
      flags = (PTE_FLAGS(*pte) & ~PTE_S) | PTE_V;

      mem = (uint64)kalloc();
      if(mem == 0){
        mem = (uint64)evict_page();
        if(mem == 0) goto err;
      }

      memmove((void*)mem, get_swap_addr(swap_index), PGSIZE);

      if(mappages(new, i, PGSIZE, (uint64)mem, flags) != 0){
        kfree((void*)mem);
        goto err;
      }

      acquire(&frametable.lock);
      struct frame *f = &frametable.f[((uint64)mem - KERNBASE) / PGSIZE];
      f->is_used = 1;
      f->p = np;
      f->va = i;
      f->rb = 1;
      release(&frametable.lock);
      np->resident_pages++;
    }
    else {
      continue; 
    }
  }
  return 0;

 err:
  uvmunmap(new, 0, i / PGSIZE, 1);
  return -1;
}

// mark a PTE invalid for user access.
// used by exec for the user stack guard page.
void
uvmclear(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  
  pte = walk(pagetable, va, 0);
  if(pte == 0)
    panic("uvmclear");
  *pte &= ~PTE_U;
}

// Copy from kernel to user.
// Copy len bytes from src to virtual address dstva in a given page table.
// Return 0 on success, -1 on error.
int
copyout(pagetable_t pagetable, uint64 dstva, char *src, uint64 len)
{
  uint64 n, va0, pa0;
  pte_t *pte;

  while(len > 0){
    va0 = PGROUNDDOWN(dstva);
    if(va0 >= MAXVA)
      return -1;
  
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0) {
      if((pa0 = vmfault(pagetable, va0, 0)) == 0) {
        return -1;
      }
    }

    pte = walk(pagetable, va0, 0);
    // forbid copyout over read-only user text pages.
    if((*pte & PTE_W) == 0)
      return -1;
      
    n = PGSIZE - (dstva - va0);
    if(n > len)
      n = len;
    memmove((void *)(pa0 + (dstva - va0)), src, n);

    len -= n;
    src += n;
    dstva = va0 + PGSIZE;
  }
  return 0;
}

// Copy from user to kernel.
// Copy len bytes to dst from virtual address srcva in a given page table.
// Return 0 on success, -1 on error.
int
copyin(pagetable_t pagetable, char *dst, uint64 srcva, uint64 len)
{
  uint64 n, va0, pa0;

  while(len > 0){
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0) {
      if((pa0 = vmfault(pagetable, va0, 0)) == 0) {
        return -1;
      }
    }
    n = PGSIZE - (srcva - va0);
    if(n > len)
      n = len;
    memmove(dst, (void *)(pa0 + (srcva - va0)), n);

    len -= n;
    dst += n;
    srcva = va0 + PGSIZE;
  }
  return 0;
}

// Copy a null-terminated string from user to kernel.
// Copy bytes to dst from virtual address srcva in a given page table,
// until a '\0', or max.
// Return 0 on success, -1 on error.
int
copyinstr(pagetable_t pagetable, char *dst, uint64 srcva, uint64 max)
{
  uint64 n, va0, pa0;
  int got_null = 0;

  while(got_null == 0 && max > 0){
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0)
      return -1;
    n = PGSIZE - (srcva - va0);
    if(n > max)
      n = max;

    char *p = (char *) (pa0 + (srcva - va0));
    while(n > 0){
      if(*p == '\0'){
        *dst = '\0';
        got_null = 1;
        break;
      } else {
        *dst = *p;
      }
      --n;
      --max;
      p++;
      dst++;
    }

    srcva = va0 + PGSIZE;
  }
  if(got_null){
    return 0;
  } else {
    return -1;
  }
}

// allocate and map user memory if process is referencing a page
// that was lazily allocated in sys_sbrk().
// returns 0 if va is invalid or already mapped, or if
// out of physical memory, and physical address if successful.
uint64
vmfault(pagetable_t pagetable, uint64 va, int read)
{
  uint64 mem;
  struct proc *p = myproc();
  p->page_faults++;

  if (va >= p->sz)
    return 0;
  va = PGROUNDDOWN(va);

  pte_t *pte = walk(pagetable, va , 1);
  if(pte==0)
    panic("error in vmfault : pte not valid 1");

  if(pte && (*pte & PTE_S)){
    int swap_index = (*pte) >> 10;
    uint64 mem = (uint64)kalloc();

    if(mem == 0){
      mem = evict_page(); 
    }

    memmove((void*)mem, get_swap_addr(swap_index), PGSIZE);

    if(mem == 0)
      panic("error in vmfault(swap) : mem == 0");

    free_swap_index(swap_index); 
    uint flags = PTE_FLAGS(*pte);
    *pte = PA2PTE(mem) | (flags & ~PTE_S) | PTE_V;

    p->page_swap_in++; 
    p->resident_pages++;

    if(*pte == 0)
      panic("Invalid pte");
    sfence_vma();

    acquire(&frametable.lock);
    struct frame *f = &frametable.f[((uint64)mem - KERNBASE) / PGSIZE];
    f->is_used = 1;
    f->p = p;
    f->va = va;
    f->rb = 1;
    release(&frametable.lock);

    return mem;
  }

  if(ismapped(pagetable, va)) {
    return 0;
  }
  mem = (uint64) kalloc();

  if(mem == 0){
    mem = evict_page();
  }

  if(mem == 0)
    panic("error in vmfault : mem == 0");

  memset((void *) mem, 0, PGSIZE);

  p->resident_pages++;

  // printf("hi\n");
  if (mappages(p->pagetable, va, PGSIZE, mem, PTE_W|PTE_U|PTE_R) != 0) {
    kfree((void *)mem);
    return 0;
  }
  //*pte = PA2PTE(mem) | PTE_V | PTE_U | PTE_R | PTE_W;
  if(*pte == 0)
    panic("Invalid pte 2");
  sfence_vma();

  acquire(&frametable.lock);
  struct frame *f = &frametable.f[(mem - KERNBASE) / PGSIZE];
  f->is_used = 1;
  f->p = p;
  f->va = va;
  f->rb = 1;
  release(&frametable.lock);

  return mem;
}

int
ismapped(pagetable_t pagetable, uint64 va)
{
  pte_t *pte = walk(pagetable, va, 0);
  if (pte == 0) {
    return 0;
  }
  if (*pte & PTE_V){
    return 1;
  }
  return 0;
}
