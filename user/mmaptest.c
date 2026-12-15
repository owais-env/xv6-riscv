#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "kernel/mman.h"
#include "kernel/memstat.h"
#include "user/user.h"

#define PG      4096
#define NP      3
#define FILE    "mmaptest.tmp"
#define SRC     "mmaptest.src"
#define MAPFAIL ((void *)-1)

static char buf[PG];

static int
freekb(void)
{
  struct memstat m;

  memstat(&m);
  return (int)(m.free_bytes / 1024);
}

static void
check(int ok, char *msg)
{
  printf("%s: %s\n", msg, ok ? "OK" : "FAILED");
  if (!ok)
    exit(1);
}

// file of NP pages; page i is filled with the letter 'a' + i
static void
makefile(void)
{
  int fd = open(FILE, O_CREATE | O_RDWR | O_TRUNC);

  for (int i = 0; i < NP; i++) {
    memset(buf, 'a' + i, PG);
    write(fd, buf, PG);
  }
  close(fd);
}

int
main(void)
{
  int fd, st, ok, b, a;
  char *p;

  // test 1: read a file through memory (and close(fd) must not matter)
  makefile();
  fd = open(FILE, O_RDONLY);
  p = mmap(0, NP * PG, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  check(p != MAPFAIL, "test1 mmap returns an address");
  ok = 1;
  for (int i = 0; i < NP; i++)
    if (p[i * PG] != 'a' + i || p[i * PG + PG - 1] != 'a' + i)
      ok = 0;
  check(ok, "test1 file contents visible through memory");
  check(munmap(p, NP * PG) == 0, "test1 munmap");

  // test 2: pages load lazily, only the touched page uses memory
  fd = open(FILE, O_RDONLY);
  p = mmap(0, NP * PG, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  b = freekb();
  ok = (p[PG] == 'b'); // touch ONE page
  a = freekb();
  printf("mapped 3 pages, touched 1: allocated %d KB (expect 4)\n", b - a);
  check(ok && b - a >= 4 && b - a <= 16, "test2 only the touched page loaded");
  munmap(p, NP * PG);

  // test 3: MAP_SHARED writes reach the file
  fd = open(FILE, O_RDWR);
  p = mmap(0, NP * PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  p[0] = 'X';
  p[PG + 5] = 'Y';
  check(munmap(p, NP * PG) == 0, "test3 munmap");
  fd = open(FILE, O_RDONLY);
  read(fd, buf, PG);
  ok = (buf[0] == 'X' && buf[1] == 'a');
  read(fd, buf, PG);
  ok = ok && (buf[5] == 'Y' && buf[6] == 'b');
  close(fd);
  check(ok, "test3 shared write reaches the file");

  // test 4: MAP_PRIVATE writes stay in memory
  makefile();
  fd = open(FILE, O_RDWR);
  p = mmap(0, NP * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
  close(fd);
  p[0] = 'Z';
  ok = (p[0] == 'Z');
  munmap(p, NP * PG);
  fd = open(FILE, O_RDONLY);
  read(fd, buf, PG);
  close(fd);
  check(ok && buf[0] == 'a', "test4 private write does not reach the file");

  // test 5: write mapping of a read-only file is refused
  fd = open(FILE, O_RDONLY);
  p = mmap(0, PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  check(p == MAPFAIL, "test5 shared write map of read-only fd rejected");

  // test 6: fork keeps the mappings
  fd = open(FILE, O_RDONLY);
  p = mmap(0, NP * PG, PROT_READ, MAP_SHARED, fd, 0);
  close(fd);
  if (fork() == 0)
    exit(p[2 * PG] == 'c' ? 0 : 1);
  wait(&st);
  check(st == 0 && p[PG] == 'b', "test6 child reads mapping after fork");
  munmap(p, NP * PG);

  // test 7: the kernel (read syscall) writes into a mapped page
  fd = open(SRC, O_CREATE | O_RDWR | O_TRUNC);
  write(fd, "hello", 5);
  close(fd);
  fd = open(FILE, O_RDWR);
  p = mmap(0, PG, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
  close(fd);
  fd = open(SRC, O_RDONLY);
  ok = (read(fd, p, 5) == 5 && memcmp(p, "hello", 5) == 0);
  close(fd);
  check(ok, "test7 read() into a mapped page");
  munmap(p, PG);

  // test 8: exit with a live mapping leaks nothing and panics nothing
  b = freekb();
  if (fork() == 0) {
    fd = open(FILE, O_RDWR);
    p = mmap(0, NP * PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    p[0] = 1;
    p[PG] = 1;
    p[2 * PG] = 1;
    exit(0); // no munmap on purpose
  }
  wait(0);
  a = freekb();
  printf("memory not returned after exit with mapping: %d KB\n", b - a);
  check(a == b, "test8 no leak after exit with live mapping");

  unlink(FILE);
  unlink(SRC);
  printf("mmaptest: ALL TESTS PASSED\n");
  exit(0);
}