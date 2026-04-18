#define T_DIR     1   // Directory
#define T_FILE    2   // File
#define T_DEVICE  3   // Device
#define sLEVELS   4

struct stat {
  int dev;     // File system's disk device
  uint ino;    // Inode number
  short type;  // Type of file
  short nlink; // Number of links to file
  uint64 size; // Size of file in bytes
};

struct mlfqinfo{
  int level;
  int ticks[sLEVELS];
  int times_scheduled;
  int total_syscalls;
};

struct vmstats{
  int page_faults;
  int page_evicted;
  int pages_swap_in;
  int pages_swap_out;
  int resident_pages;
};