#include "kernel/types.h"
#include "kernel/memstat.h"
#include "user/user.h"

#define PG  4096
#define NPG 1024 // 4 MB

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

int
main(void)
{
  int st, before, after;
  char *p = sbrk(NPG * PG);

  if (p == SBRK_ERROR) {
    printf("sbrk failed\n");
    exit(1);
  }
  for (int i = 0; i < NPG; i++)
    p[i * PG] = i % 100;

  // test 1: fork must not copy the whole 4 MB
  before = freekb();
  if (fork() == 0) {
    sleep(5);
    exit(0);
  }
  after = freekb();
  printf("fork of a 4 MB process used %d KB\n", before - after);
  check(before - after < 512, "test1 fork shares memory");
  wait(0);

  // test 2: child copies only the pages it writes; parent is unaffected
  if (fork() == 0) {
    int b = freekb();
    for (int i = 0; i < 10; i++)
      p[i * PG] = 99;
    int a = freekb();
    printf("child wrote 10 pages and copied %d KB (expect about 40)\n", b - a);
    exit((b - a >= 40 && b - a <= 48) ? 0 : 1);
  }
  wait(&st);
  check(st == 0, "test2a child copies only written pages");
  int ok = 1;
  for (int i = 0; i < 10; i++)
    if (p[i * PG] != i % 100)
      ok = 0;
  check(ok, "test2b parent data unchanged");

  // test 3: kernel writing into a shared page (copyout path)
  int fds[2];
  pipe(fds);
  write(fds[1], "hello", 5);
  char *buf = p + 500 * PG;
  strcpy(buf, "parent");
  if (fork() == 0) {
    read(fds[0], buf, 5);
    buf[5] = 0;
    exit(strcmp(buf, "hello") == 0 ? 0 : 1);
  }
  wait(&st);
  check(st == 0, "test3a child read() into shared page");
  check(strcmp(buf, "parent") == 0, "test3b parent page unchanged");
  close(fds[0]);
  close(fds[1]);

  // test 4: many children, then check no memory leaked
  before = freekb();
  for (int k = 0; k < 20; k++) {
    if (fork() == 0) {
      for (int i = 0; i < NPG; i += 7)
        p[i * PG] = k;
      exit(0);
    }
  }
  for (int k = 0; k < 20; k++)
    wait(0);
  after = freekb();
  printf("memory not returned after 20 children: %d KB\n", before - after);
  check(before == after, "test4 no leak");

  printf("cowtest: ALL TESTS PASSED\n");
  exit(0);
}