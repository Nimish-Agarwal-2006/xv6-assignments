#include "kernel/types.h"
#include "user/user.h"


void waste_time(int n) {
    volatile int i;
    for (i = 0; i < n * 1000000; i++) {
        // Spin to burn CPU cycles
    }
}

int main(void)
{
  printf("\n=== PART A: Warm-up ===\n");
  hello();
  printf("getpid2 returns: %d (Expected same as pid)\n", getpid2());

  printf("\n=== PART B: Process Relations ===\n");
  int pid = fork();

  if(pid == 0) {
      // --- CHILD ---
      printf("Child: My PID is %d\n", getpid());
      printf("Child: My Parent is %d\n", getppid());
      
      waste_time(20); 
      exit(0);
  } 
  else {
      waste_time(10); 

      printf("Parent: Active children count: %d (Expected 1)\n", getnumchild());

      wait(0);
      printf("Parent: Child exited. Active children: %d (Expected 0)\n", getnumchild());
  }

  printf("\n=== PART C: System Call Accounting ===\n");
  
  int start = getsyscount();
  getpid(); 
  getpid(); 
  getpid();
  int end = getsyscount();
  printf("My Syscall Count: %d -> %d (Diff: %d)\n", start, end, end-start);

  pid = fork();
  if(pid == 0) {
      getpid(); getpid(); getpid();
      exit(0);
  } 
  else {
     
      waste_time(10); 
      
     
      int c_count = getchildsyscount(pid);
      printf("Child (PID %d) Syscall Count: %d (Expected >= 3)\n", pid, c_count);
      
      wait(0);
  }

  printf("\nALL TESTS COMPLETED\n");
  exit(0);
}