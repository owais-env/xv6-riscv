//
// 2 MB superpages. A superpage is a level-1 leaf PTE in the Sv39 page
// table: one entry maps 2 MB (512 pages) with no level-0 table.
// Physical superpages come from a pool reserved at boot, because they
// must be 2 MB aligned and physically contiguous.
//

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "proc.h"
#include "super.h"

static struct {
  struct spinlock lock;
  char used[NSUPERPAGES];
} spool;

void
superinit(void)
{
  initlock(&spool.lock, "spool");
}

// take one 2 MB-aligned superpage from the pool. Returns its physical
// address, or 0 if the pool is empty.
uint64
ksuperalloc(void)
{
  uint64 pa = 0;

  acquire(&spool.lock);
  for (int i = 0; i < NSUPERPAGES; i++) {
    if (!spool.used[i]) {
      spool.used[i] = 1;
      pa = SUPERPOOL_BASE + i * SUPERPGSIZE;
      break;
    }
  }
  release(&spool.lock);
  return pa;
}

void
ksuperfree(uint64 pa)
{
  uint64 i;

  if (pa < SUPERPOOL_BASE || pa >= PHYSTOP || pa % SUPERPGSIZE != 0)
    panic("ksuperfree");
  i = (pa - SUPERPOOL_BASE) / SUPERPGSIZE;
  acquire(&spool.lock);
  if (!spool.used[i])
    panic("ksuperfree: not allocated");
  spool.used[i] = 0;
  release(&spool.lock);
}

// number of free superpages in the pool.
int
ksuperfreecount(void)
{
  int n = 0;

  acquire(&spool.lock);
  for (int i = 0; i < NSUPERPAGES; i++)
    if (!spool.used[i])
      n++;
  release(&spool.lock);
  return n;
}

// Map a 2 MB superpage: a leaf entry at LEVEL 1 of the page table.
// va and pa must be 2 MB aligned.
int
mapsuper(pagetable_t pagetable, uint64 va, uint64 pa, int perm)
{
  pte_t *pte;
  pagetable_t l1;

  if (va % SUPERPGSIZE != 0 || pa % SUPERPGSIZE != 0)
    panic("mapsuper: not aligned");

  pte = &pagetable[PX(2, va)]; // level-2 entry -> level-1 table
  if (*pte & PTE_V) {
    l1 = (pagetable_t)PTE2PA(*pte);
  } else {
    if ((l1 = (pagetable_t)kalloc()) == 0)
      return -1;
    memset(l1, 0, PGSIZE);
    *pte = PA2PTE(l1) | PTE_V;
  }

  pte = &l1[PX(1, va)]; // level-1 entry: the leaf itself
  if (*pte & PTE_V)
    panic("mapsuper: remap");
  *pte = PA2PTE(pa) | perm | PTE_V | PTE_SUPER;
  return 0;
}

// Remove a superpage mapping. Returns its physical address, or 0.
uint64
unmapsuper(pagetable_t pagetable, uint64 va)
{
  pte_t *pte = walk(pagetable, va, 0);
  uint64 pa;

  if (pte == 0 || (*pte & PTE_V) == 0 || (*pte & PTE_SUPER) == 0)
    return 0;
  pa = PTE2PA(*pte);
  *pte = 0;
  return pa;
}

// void *superalloc(void): map a zeroed 2 MB superpage into the process.
uint64
sys_superalloc(void)
{
  struct proc *p = myproc();
  uint64 pa, va;
  int i;

  if (PGROUNDUP(p->sz) > SUPERBASE)
    return -1;
  for (i = 0; i < NSUPER; i++)
    if (p->super_pa[i] == 0)
      break;
  if (i == NSUPER)
    return -1; // per-process limit
  if ((pa = ksuperalloc()) == 0)
    return -1; // pool empty

  memset((void *)pa, 0, SUPERPGSIZE); // never leak the previous owner's data
  va = SUPERBASE + i * SUPERPGSIZE;
  if (mapsuper(p->pagetable, va, pa, PTE_R | PTE_W | PTE_U) < 0) {
    ksuperfree(pa);
    return -1;
  }
  p->super_pa[i] = pa;
  return va;
}

// int superfree(void *va)
uint64
sys_superfree(void)
{
  struct proc *p = myproc();
  uint64 va;
  int i;

  argaddr(0, &va);
  if (va < SUPERBASE || (va - SUPERBASE) % SUPERPGSIZE != 0)
    return -1;
  i = (va - SUPERBASE) / SUPERPGSIZE;
  if (i >= NSUPER || p->super_pa[i] == 0)
    return -1;
  unmapsuper(p->pagetable, va);
  ksuperfree(p->super_pa[i]);
  p->super_pa[i] = 0;
  return 0;
}

// int ptlevel(void *va): 0 = 4 KB page, 1 = 2 MB superpage, -1 = unmapped.
uint64
sys_ptlevel(void)
{
  uint64 va;

  argaddr(0, &va);
  return ptlevel(myproc()->pagetable, va);
}

// release all superpages of p (exit and exec). The leaf entries must be
// removed before the page table is freed, or freewalk() panics.
void
super_free_all(struct proc *p, pagetable_t pagetable)
{
  for (int i = 0; i < NSUPER; i++) {
    if (p->super_pa[i] == 0)
      continue;
    unmapsuper(pagetable, SUPERBASE + i * SUPERPGSIZE);
    ksuperfree(p->super_pa[i]);
    p->super_pa[i] = 0;
  }
}

// fork: the child gets its own copy of every superpage (no COW for these).
int
super_fork(struct proc *p, struct proc *np)
{
  for (int i = 0; i < NSUPER; i++) {
    uint64 pa;

    if (p->super_pa[i] == 0)
      continue;
    if ((pa = ksuperalloc()) == 0)
      return -1;
    memmove((void *)pa, (void *)p->super_pa[i], SUPERPGSIZE);
    if (mapsuper(np->pagetable, SUPERBASE + i * SUPERPGSIZE, pa,
                 PTE_R | PTE_W | PTE_U) < 0) {
      ksuperfree(pa);
      return -1;
    }
    np->super_pa[i] = pa;
  }
  return 0;
}