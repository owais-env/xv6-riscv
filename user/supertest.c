#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/memstat.h"
#include "user/user.h"

#define PG    4096
#define SUPER (2 * 1024 * 1024)
#define FAIL  ((void *)-1)

static int
freekb(void)
{
  struct memstat m;

  memstat(&m);
  return (int)(m.free_bytes / 1024);
}

static int
freesuper(void)
{
  struct memstat m;

  memstat(&m);
  return (int)m.free_superpages;
}

static void
check(int ok, char *msg)
{
  printf("%s: %s\n", msg, ok ? "OK" : "FAILED");
  if (!ok)
    exit(1);
}

int
main(void)
{
  int ok, b, a, base, st, n;
  char *s, *h;
  void *ps[5];
  int fds[2];

  // test 1: allocation, alignment, zero fill
  base = freesuper();
  s = superalloc();
  check(s != FAIL, "test1 superalloc returns an address");
  check(((uint64)s % SUPER) == 0, "test1 address is 2 MB aligned");
  check(freesuper() == base - 1, "test1 one superpage taken from the pool");
  ok = 1;
  for (int i = 0; i < SUPER / PG; i++)
    if (s[i * PG] != 0 || s[i * PG + PG - 1] != 0)
      ok = 0;
  check(ok, "test1 superpage is zero filled");

  // test 2: the page table really uses a level-1 leaf
  h = sbrk(PG);
  h[0] = 1;
  check(ptlevel(h) == 0, "test2 normal page is a level-0 (4 KB) mapping");
  ok = 1;
  for (int i = 0; i < SUPER / PG; i++)
    if (ptlevel(s + i * PG) != 1)
      ok = 0;
  check(ok, "test2 all 512 pages of the superpage use ONE level-1 entry");

  // test 3: the whole 2 MB is usable
  for (int i = 0; i < SUPER / PG; i++)
    s[i * PG + 7] = (char)(i % 251);
  ok = 1;
  for (int i = 0; i < SUPER / PG; i++)
    if (s[i * PG + 7] != (char)(i % 251))
      ok = 0;
  check(ok, "test3 read/write all 2 MB");

  // test 4: memory cost of 2 MB, normal pages vs superpage
  b = freekb();
  h = sbrk(SUPER);
  a = freekb();
  printf("2 MB with normal pages: %d KB of RAM (data + page table), 512 PTEs\n",
         b - a);
  sbrk(-SUPER);
  superfree(s);
  check(ptlevel(s) == -1, "test4 mapping is gone after superfree");
  b = freekb();
  s = superalloc();
  a = freekb();
  printf("2 MB with a superpage:  %d KB of normal RAM + 1 pool superpage, 1 PTE\n",
         b - a);
  check(b - a <= 8, "test4 superpage needs no data pages from normal RAM");
  check(s[3 * PG + 7] == 0, "test4 reused superpage was cleared");

  // test 5: system calls with a superpage buffer (copyin and copyout)
  pipe(fds);
  memmove(s + 3 * PG + 100, "hello", 5);
  write(fds[1], s + 3 * PG + 100, 5);
  read(fds[0], s + 5 * PG + 20, 5);
  check(memcmp(s + 5 * PG + 20, "hello", 5) == 0,
        "test5 read()/write() through a superpage buffer");
  close(fds[0]);
  close(fds[1]);

  // test 6: fork gives the child its own copy
  s[0] = 7;
  b = freesuper();
  if (fork() == 0) {
    ok = (s[0] == 7 && freesuper() == b - 1);
    s[0] = 9;
    exit(ok ? 0 : 1);
  }
  wait(&st);
  check(st == 0, "test6 child got its own copy of the superpage");
  check(s[0] == 7 && freesuper() == b, "test6 parent unchanged, pool restored");

  // test 7: free and invalid use
  check(superfree(s) == 0, "test7 superfree");
  check(superfree(s) == -1, "test7 double free rejected");
  check(freesuper() == base, "test7 pool restored");

  // test 8: per-process limit
  n = 0;
  for (int i = 0; i < 5; i++) {
    ps[i] = superalloc();
    if (ps[i] != FAIL)
      n++;
  }
  printf("allocated %d superpages in one process\n", n);
  check(n == 4 && ps[4] == FAIL, "test8 per-process limit (4) enforced");
  for (int i = 0; i < 4; i++)
    superfree(ps[i]);

  // test 9: exit without superfree returns everything
  b = freekb();
  if (fork() == 0) {
    superalloc();
    superalloc();
    exit(0);
  }
  wait(0);
  check(freesuper() == base && freekb() == b,
        "test9 exit returns superpages and page tables");

  // test 10: exec returns superpages too
  if (fork() == 0) {
    char *argv[] = {"echo", "exec-ok", 0};
    superalloc();
    exec("echo", argv);
    exit(1);
  }
  wait(0);
  check(freesuper() == base, "test10 exec returns superpages");

  printf("supertest: ALL TESTS PASSED\n");
  exit(0);
}