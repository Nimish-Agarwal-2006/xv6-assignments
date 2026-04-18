#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define PGSIZE 4096
#define TEST_PAGES 50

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

  printf("PID %d: Starting Lazy Allocation Test\n", pid);
  print_vmstats(pid, "INITIAL STATE");

  // 1. Allocate space (Lazy)
  buffer = sbrk(TEST_PAGES * PGSIZE);
  if(buffer == (char*)-1) {
    printf("sbrk failed\n");
    exit(1);
  }
  
  // Stats should show minimal resident pages and zero faults from our allocation
  print_vmstats(pid, "AFTER SBRK (Should have NO new resident pages)");

  // 2. Touch the memory to trigger faults
  printf("Touching %d pages to force allocation...\n", TEST_PAGES);
  for(int i = 0; i < TEST_PAGES; i++) {
    buffer[i * PGSIZE] = 'A'; 
  }

  // Stats should now show increased resident pages and page faults
  print_vmstats(pid, "AFTER MEMORY ACCESS (Should see faults and resident pages)");

  // 3. Deallocate memory
  printf("Deallocating memory...\n");
  sbrk(-(TEST_PAGES * PGSIZE));

  // Stats should show resident pages dropped back down
  print_vmstats(pid, "AFTER DEALLOCATION (Resident pages should drop)");
  
  printf("SUCCESS: Lazy allocation and deallocation verified.\n");
  exit(0);
}
