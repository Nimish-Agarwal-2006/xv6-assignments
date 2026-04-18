# Programming Assignment 1

In this Assigmnet we added a few new user-defined system calls. We learned how to implement them , how to maintain locking discipline and hoe to handle system errors. 

## Implemented Features

The following system calls were added to the kernel and exposed to user space:

### Task A. Warm-up System Calls
* **`hello()`** (A1): A basic system call that prints "hello from the kernel!".
* **`getpid2()`** (A2): A custom implementation of the `getpid()` to understand the logic behind its working.

### Task B. Process Relationships
* **`getppid()`** (B1): Returns the Process ID (PID) of the calling process's parent. The design choice made here is that since every running function have a parent, when the parent of the process is init or if the parent's parent->killed is set to 1 then, we return -1, else we return the pid of the parent function.


* **`getnumchild()`** (B2): Returns the number of active (non-zombie) children currently belonging to the calling process.We lock the table using wait_lock and then for each process check if the calling function is their parent or not , and incrementing the counter if its the parent andd is not zombie or unused.

### Task C.System Call Accounting
* **`getsyscount()`** (C1/C2): Returns the total number of system calls invoked by the current process since its creation including itself.I created a new variable in the struct proc which stores the no of syscall invoked by that process. 
* **`getchildsyscount(int pid)`** (C3): Returns the total number of system calls invoked by a specific child process identified by pid.
We lock the entire table and keep checking all process that the calling function is their parent or not if it is, then we match the pis, if the pid matches then we return its no of syscalll else -1.
---
## Files Modified
```
XV6-RISCV\
|__kernel\
    |__defs.h
    |__proc.c
    |__proc.h
    |__syscall.c
    |__syscall.h
    |__sysproc.c
    |
|__user\
    |__hello.c
    |__test_cases.c
    |__user.h
    |__usys.pl
    |
|__readme.md
|__Makefile
```
## Testing (`hello.c`)

The `hello.c` user program serves as the primary verification tool. It is implemented in /user/ to make the verification process simpler . It exercises all implemented features in a single execution flow:


### xv6 System Call Tests

### 1. Initial Stats (`getsyscount`)
Verifies that the system call counter activates immediately upon process creation and tracks calls accurately.

### 2. Fork/Exec Flow (`getchildsyscount`)
Ensures that a child's system call count is preserved and accessible by the parent even after the child replaces its memory using `exec`.

### 3. Child Counting (`getnumchild`)
Checks that the kernel correctly tracks the number of active children, incrementing on `fork()` and decrementing on `wait()`.

### 4. Orphan Adoption (`getppid`)
Simulates a parent exiting before its child to verify that the OS correctly reparents the orphan to `init` (PID 1).

### 5. API Sanity (`getpid2`)
A regression test comparing the new `getpid2()` against the standard `getpid()` to ensure they return identical values.

### Usage
Replace the modified files with these files and then first
```bash
$ make clean
```
 then 
 ```bash
 make qemu 
 ```


Boot into qemu and run:
```bash
$ hello
```



---