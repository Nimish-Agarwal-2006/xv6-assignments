#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define PGSIZE 4096
// Pick a number that exceeds physical frames but fits safely within MAX_SP (256 slots)
#define TEST_PAGES 200 
#define THRASH_PASSES 3

void print_vmstats(int pid, char *label) {
  struct vmstats info;
  if(getvmstats(pid, &info) < 0) return;
  printf("--- %s ---\n", label);
  printf("  Res: %d | Faults: %d | Evicted: %d | Out: %d | In: %d\n", 
          info.resident_pages, info.page_faults, info.page_evicted,
          info.pages_swap_out, info.pages_swap_in);
}

int main(int argc, char *argv[]) {
  int pid = getpid();
  char *buffer;

  printf("PID %d: Starting Thrashing Test (%d passes)\n", pid, THRASH_PASSES);

  buffer = sbrk(TEST_PAGES * PGSIZE);
  if(buffer == (char*)-1) exit(1);

  // Initialize data
  for(int i = 0; i < TEST_PAGES; i++) {
    buffer[i * PGSIZE] = (char)(i % 256);
  }

  // Thrash the memory by repeatedly accessing it sequentially
  for(int pass = 1; pass <= THRASH_PASSES; pass++) {
    printf("Pass %d: Reading and modifying all pages...\n", pass);
    
    for(int i = 0; i < TEST_PAGES; i++) {
      // Verify previous pass data
      char expected = (pass == 1) ? (char)(i % 256) : (char)((i + pass - 1) % 256);
      if(buffer[i * PGSIZE] != expected) {
        printf("CRITICAL: Data lost during thrashing at pass %d, page %d!\n", pass, i);
        exit(1);
      }
      
      // Mutate for the next pass to ensure dirty pages are swapped out correctly
      buffer[i * PGSIZE] = (char)((i + pass) % 256);
    }
  }

  print_vmstats(pid, "FINAL STATE AFTER THRASHING (Expect massive Out/In counts)");
  printf("SUCCESS: System survived heavy thrashing without deadlocks or corruption.\n");
  
  exit(0);
}
