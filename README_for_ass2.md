# Author
Nimish Agarwal
CS24BTECH11044

# 🚀 xv6-riscv MLFQ Scheduler

> A custom Multi-Level Feedback Queue (MLFQ) scheduler for the xv6 operating system. It is designed to run smoothly on multiple processors, adjust process time limits, keep interactive programs fast, and prevent any process from being ignored.

---

## 📑 Table of Contents

1. [Core Features](#-core-features)
2. [Implemented System Calls](#-implemented-system-calls)
3. [Scheduler Design & Decisions](#-scheduler-design--decisions)
4. [Technical Implementation & Locking](#-technical-implementation--locking)
5. [Experimental Analysis](#-experimental-analysis)
6. [AI Collaboration & Acknowledgments](#-ai-collaboration--acknowledgments)
7. [Usage Guide](#-usage-guide)

---

## ✨ Core Features

* **Four Priority Levels:** Uses four separate queues, starting from Level 0 (highest priority) down to Level 3 (lowest priority).
* **Growing Time Limits:** Lower priority queues get more time to run (2, 4, 8, and 16 ticks). This keeps quick tasks fast while letting heavy background tasks get more work done at once.
* **Multi-Core Support:** Built to work safely on 8 processors at the same time using careful locks.
* **Interactive Task Protection:** Checks if a program is doing a lot of I/O (like reading user input). If it is, it keeps its high priority so the system stays responsive.
* **Anti-Starvation:** Moves all programs back to the top priority queue every 128 ticks, ensuring no background task is forgotten.

---

## Implemented System Calls

### 1. `getmlfqinfo(int pid, struct mlfqinfo *info)`
This helps us test and evaluate how well the scheduler is working. 
* **What it returns:** The process's current level, total times it was scheduled, total system calls made, and how many ticks it spent at each priority level.

### 2. `getlevel()`
A simple call that lets a user-space program check its own current priority level (0 to 3).

---

## Scheduler Design & Decisions

### 1. Doubling Time Limits
We designed the time limits to double as you go down the levels. 
* **Level 0 (2 ticks):** Built for fast, immediate responses.
* **Level 3 (16 ticks):** Built for heavy lifting.
If a task needs more than 14 ticks to finish its work, it is probably a heavy calculation and shouldn't interrupt the fast, interactive programs.

### 2. Protecting System Calls
We wanted to make sure things like the shell stay snappy. 
* **The Rule:** If a program makes equal or more system calls than the CPU ticks it used, we don't drop its priority. 
* **How it works:** We count system calls at the start of its turn. Even if it uses its full 2 ticks, if it was busy talking to the system (making at least 2 system calls), it gets to stay in Level 0.

### 3. Fair Priority Resets (Preventing Starvation)
Normally, if a lot of high-priority tasks keep arriving, low-priority tasks will never run.
* **The Solution:** Every 128 ticks, we move everyone back to Level 0.
* **Who gets boosted:** We boost running, runnable, and even sleeping processes. Boosting sleeping processes means that when they finally wake up from an I/O wait, they start right at the top instead of being punished.

---

## Technical Implementation & Locking

### Managing Multiple Processors safely
Running on 8 cores can cause crashes if two processors try to grab the same data. Here is how we fixed that:
1. **Individual Queue Locks:** Instead of one giant lock for the whole scheduler, each of the 4 queues has its own lock. This lets different processors pick up different tasks at the exact same time.
2. **Strict Lock Order:** We follow a very specific order when locking to prevent the system from deadlocking (freezing).
3. **Safe Memory Copying:** For `getmlfqinfo`, we gather the data while holding the process lock, let go of the lock, and *then* copy the data to the user. This stops the kernel from freezing up during a slow memory transfer.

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

## AI Collaboration & Acknowledgments

This project was built with the help of **Gemini (Google AI)** acting as an assistant. Gemini helped with:
* **Debugging Locks:** Finding tricky bugs when testing on 8 cores.
* **Code Quality:** Improving how `getmlfqinfo` handles memory safely.
* **Testing:** Brainstorming how to build the `p2_test` program to gather data.
* **Writing:** Helping to format and organize this documentation.

*Note: The actual scheduler logic, queues, and code implementation were completely written by me.*

---

## Usage Guide

### Compilation
```bash
make clean
make qemu CPUS=8