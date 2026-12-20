// 2 MB superpages (Sv39 level-1 leaf PTEs)
#define SUPERPGSIZE    (512L * PGSIZE)                       // 2 MB
#define NSUPERPAGES    8                                     // physical pool size
#define SUPERPOOL_BASE (PHYSTOP - NSUPERPAGES * SUPERPGSIZE) // pool: top 16 MB of RAM
#define SUPERBASE      (1L << 30)                            // user VA of slot 0 (1 GB)