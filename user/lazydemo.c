#include "kernel/types.h"
#include "kernel/memstat.h"
#include "user/user.h"

#define MB (1024 * 1024)

static void
show(char *label)
{
  struct memstat m;

  memstat(&m);
  printf("%s: free=%d KB virt=%d KB resident=%d pages faults=%d\n", label,
         (int)(m.free_bytes / 1024), (int)(m.virt_bytes / 1024),
         (int)m.resident_pages, (int)m.lazy_faults);
}

int
main(void)
{
  show("start                 ");
  char *a = sbrk(8 * MB); // eager
  if (a == SBRK_ERROR) {
    printf("sbrk failed\n");
    exit(1);
  }
  show("after sbrk 8MB (eager)");
  char *b = sbrklazy(8 * MB); // lazy
  if (b == SBRK_ERROR) {
    printf("sbrklazy failed\n");
    exit(1);
  }
  show("after sbrklazy 8MB    ");
  for (int i = 0; i < 100; i++)
    b[i * 4096] = 1;
  show("after touching 100 pg ");
  exit(0);
}