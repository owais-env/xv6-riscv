#include "kernel/types.h"
#include "kernel/memstat.h"
#include "user/user.h"

#define PG     4096
#define NPAGES 1024 // 4 MB region

static void
faultaround(int n, int stride)
{
  struct memstat m;

  setfaultaround(n);
  char *p = sbrklazy(NPAGES * PG);
  if (p == SBRK_ERROR)
    exit(1);
  for (int i = 0; i < NPAGES; i += stride)
    p[i * PG] = 1;
  memstat(&m);
  printf("faultaround=%d stride=%d: faults=%d prefetched=%d resident=%d\n", n,
         stride, (int)m.lazy_faults, (int)m.prefetched,
         (int)m.resident_pages);
}

static void
limit(void)
{
  setmemlimit(512 * 1024); // 512 KB of resident memory
  char *p = sbrklazy(NPAGES * PG);
  if (p == SBRK_ERROR)
    exit(1);
  for (int i = 0; i < NPAGES; i++)
    p[i * PG] = 1;
  printf("memlimit NOT enforced\n");
}

int
main(void)
{
  int ns[] = {1, 4, 16};
  int strides[] = {1, 16};
  int st;

  printf("--- E2: fault-around (sequential, then sparse access) ---\n");
  for (int s = 0; s < 2; s++) {
    for (int k = 0; k < 3; k++) {
      if (fork() == 0) {
        faultaround(ns[k], strides[s]);
        exit(0);
      }
      wait(0);
    }
  }

  printf("--- E3: memory limit ---\n");
  if (fork() == 0) {
    limit();
    exit(0);
  }
  wait(&st);
  if (st != 0)
    printf("child was stopped at the limit: OK\n");
  exit(0);
}