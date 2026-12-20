// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"
#include "super.h"
void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

struct {
  struct spinlock lock;
  struct run *freelist;
  int refcnt[(PHYSTOP - KERNBASE) / PGSIZE]; // references per physical page
} kmem;

#define PA2IDX(pa) (((uint64)(pa) - KERNBASE) / PGSIZE)

void
kinit()
{
  initlock(&kmem.lock, "kmem");
  superinit();
  freerange(end, (void *)SUPERPOOL_BASE); // the top 16 MB are the superpage pool
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char *)PGROUNDUP((uint64)pa_start);
  for (; p + PGSIZE <= (char *)pa_end; p += PGSIZE) {
    kmem.refcnt[PA2IDX(p)] = 1; // so kfree() brings it down to 0
    kfree(p);
  }
}

// Free the page of physical memory pointed at by pa,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void *pa)
{
  struct run *r;

  if (((uint64)pa % PGSIZE) != 0 || (char *)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  // a page can be shared: only free it when the last reference is gone.
  acquire(&kmem.lock);
  if (kmem.refcnt[PA2IDX(pa)] < 1)
    panic("kfree: refcnt");
  kmem.refcnt[PA2IDX(pa)]--;
  if (kmem.refcnt[PA2IDX(pa)] > 0) {
    release(&kmem.lock);
    return;
  }
  release(&kmem.lock);

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run *)pa;

  acquire(&kmem.lock);
  r->next = kmem.freelist;
  kmem.freelist = r;
  release(&kmem.lock);
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *
kalloc(void)
{
  struct run *r;

  acquire(&kmem.lock);
  r = kmem.freelist;
  if (r) {
    kmem.freelist = r->next;
    kmem.refcnt[PA2IDX(r)] = 1;
  }
  release(&kmem.lock);

  if (r)
    memset((char *)r, 5, PGSIZE); // fill with junk
  return (void *)r;
}

// add one reference to a physical page (page is now shared).
void
kincref(void *pa)
{
  acquire(&kmem.lock);
  kmem.refcnt[PA2IDX(pa)]++;
  release(&kmem.lock);
}

// how many page tables map this physical page.
int
krefcount(void *pa)
{
  int n;

  acquire(&kmem.lock);
  n = kmem.refcnt[PA2IDX(pa)];
  release(&kmem.lock);
  return n;
}
// Return the number of free bytes of physical memory.
uint64
kfreemem(void)
{
  struct run *r;
  uint64 n = 0;

  acquire(&kmem.lock);
  for (r = kmem.freelist; r; r = r->next)
    n++;
  release(&kmem.lock);
  return n * PGSIZE;
}
