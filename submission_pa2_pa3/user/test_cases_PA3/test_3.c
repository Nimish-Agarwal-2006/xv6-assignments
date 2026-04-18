#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define PGSIZE 4096
// High enough to force swapping when combined with a fork
#define TEST_PAGES 150 

void print_vmstats(int pid, char *label) {
  struct vmstats info;
  if(getvmstats(pid, &info) < 0) return;
  printf("--- %s (PID: %d) ---\n", label, pid);
  printf("  Res: %d | Faults: %d | Evicted: %d | Out: %d | In: %d\n", 
          info.resident_pages, info.page_faults, info.page_evicted,
          info.pages_swap_out, info.pages_swap_in);
}

int main(int argc, char *argv[]) {
  int pid = getpid();
  char *buffer;

  printf("PID %d: Starting Fork-Swap Inheritance Test\n", pid);

  buffer = sbrk(TEST_PAGES * PGSIZE);
  if(buffer == (char*)-1) exit(1);

  // 1. Write unique data
  for(int i = 0; i < TEST_PAGES; i++) {
    buffer[i * PGSIZE] = (char)(i % 100);
  }

  print_vmstats(pid, "PARENT BEFORE FORK (Pages should be swapped out)");

  // 2. Fork while pages are in swap
  int cpid = fork();
  
  if (cpid == 0) {
    // CHILD PROCESS
    int child_pid = getpid();
    printf("Child PID %d checking inherited memory...\n", child_pid);
    print_vmstats(child_pid, "CHILD INITIAL STATE");

    for(int i = 0; i < TEST_PAGES; i++) {
      if(buffer[i * PGSIZE] != (char)(i % 100)) {
        printf("CRITICAL: Child memory corrupted at page %d!\n", i);
        exit(1);
      }
    }
    printf("SUCCESS: Child verified all inherited swap data.\n");
    print_vmstats(child_pid, "CHILD AFTER READ (Should have high swap_in/faults)");
    exit(0);
  } else {
    // PARENT PROCESS
    wait(0);
    printf("Parent PID %d verifying its own memory remains intact...\n", pid);
    for(int i = 0; i < TEST_PAGES; i++) {
      if(buffer[i * PGSIZE] != (char)(i % 100)) {
        printf("CRITICAL: Parent memory corrupted at page %d after child exit!\n", i);
        exit(1);
      }
    }
    printf("SUCCESS: Parent memory intact. Fork-Swap logic verified.\n");
  }
  
  exit(0);
}
