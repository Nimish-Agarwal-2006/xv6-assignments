#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

void print_stats(int pid, char* label) {
    struct mlfqinfo info;
    if(getmlfqinfo(pid, &info) == 0) {
        printf("\n[%s] PID: %d\n", label, pid);
        printf("Current Level: %d\n", info.level);
        printf("Times Scheduled: %d\n", info.times_scheduled);
        printf("Total Syscalls: %d\n", info.total_syscalls);
        printf("Ticks: [L0: %d, L1: %d, L2: %d, L3: %d]\n", 
                info.ticks[0], info.ticks[1], info.ticks[2], info.ticks[3]);
    }
}

void cpu_bound() {
    volatile int x = 0;
    // Run long enough to ensure demotion through all 4 levels
    while(1) {
        x += 1;
    }
    exit(0);
}

void interactive() {
    // Spam syscalls to keep ΔS >= ΔT
    for(int i = 0; i < 100000; i++) {
        getpid();
    }
    exit(0);
}

int main(int argc, char *argv[]) {
    int pid;

    printf("--- Starting Sequential MLFQ Evaluation ---\n");

    // TEST 1: CPU-BOUND (Demotion Test)
    printf("\nRunning Test 1: CPU-Bound (Expected: Migration to L3)\n");
    pid = fork();
    if(pid == 0) cpu_bound();
    
    // Periodically check stats while it's running
    pause(100); 
    print_stats(pid, "CPU-BOUND LIVE STATS");
    kill(pid);
    wait(0);

    // TEST 2: INTERACTIVE (Retention Test)
    printf("\nRunning Test 2: Interactive (Expected: Stay at L0)\n");
    pid = fork();
    if(pid == 0) interactive();
    
    pause(10);
    print_stats(pid, "INTERACTIVE LIVE STATS");
    wait(0);

    // TEST 3: GLOBAL BOOST (Starvation Test)
    printf("\nRunning Test 3: Global Boost (Expected: L3 -> L0 jump)\n");
    pid = fork();
    if(pid == 0) {
        // Infinite loop to wait for the 128-tick boost
        while(1) { (void)0; }
    }
    
    // Wait long enough for at least one boost cycle (128 ticks)
    pause(150); 
    print_stats(pid, "BOOST CHECK (Look for Ticks in L0 and L3)");
    
    kill(pid);
    wait(0);

    printf("\nAll tests completed.\n");
    exit(0);
}