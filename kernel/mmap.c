//
// mmap / munmap: map files into a process's address space.
// mmap() only records a region (a VMA). The pages are loaded from the
// file lazily by vma_fault() when the process first touches them.
//

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"
#include "mman.h"

// find the mapping that contains virtual address va, or 0.
static struct vma *
vma_find(struct proc *p, uint64 va)
{
  for (int i = 0; i < NVMA; i++) {
    struct vma *v = &p->vmas[i];
    if (v->used && va >= v->addr && va < v->addr + v->len)
      return v;
  }
  return 0;
}

// write one loaded page of mapping v back to its file.
static void
writeback(struct vma *v, pagetable_t pagetable, uint64 a)
{
  struct inode *ip = v->f->ip;
  uint64 pa = walkaddr(pagetable, a);
  uint foff = v->off + (a - v->addr);
  int max = ((MAXOPBLOCKS - 1 - 1 - 2) / 2) * BSIZE;
  int i, r, n, n1;

  if (pa == 0)
    return;

  // never grow the file: write only the part inside the current size.
  ilock(ip);
  n = PGSIZE;
  if (foff >= ip->size)
    n = 0;
  else if (foff + n > ip->size)
    n = ip->size - foff;
  iunlock(ip);

  // a transaction can only write a few blocks, so write in chunks.
  for (i = 0; i < n; i += r) {
    n1 = n - i;
    if (n1 > max)
      n1 = max;
    begin_op();
    ilock(ip);
    r = writei(ip, 0, pa + i, foff + i, n1);
    iunlock(ip);
    end_op();
    if (r != n1)
      break;
  }
}

// drop the loaded pages in [va, va+len) of mapping v.
// shared + writable mappings are written back to the file first.
static void
vma_unmap_pages(struct vma *v, pagetable_t pagetable, uint64 va, uint64 len)
{
  for (uint64 a = va; a < va + len; a += PGSIZE) {
    if (!ismapped(pagetable, a))
      continue; // never touched: nothing to do
    if ((v->flags & MAP_SHARED) && (v->prot & PROT_WRITE))
      writeback(v, pagetable, a);
    uvmunmap(pagetable, a, 1, 1);
  }
}

// void *mmap(void *addr, uint64 length, int prot, int flags, int fd, uint64 off)
// Simplified: addr and off must be 0. The kernel picks the address.
uint64
sys_mmap(void)
{
  uint64 addr, len, off;
  int prot, flags, fd, i;
  struct file *f;
  struct proc *p = myproc();
  struct vma *v = 0;
  uint64 top = TRAPFRAME;

  argaddr(0, &addr);
  argaddr(1, &len);
  argint(2, &prot);
  argint(3, &flags);
  argint(4, &fd);
  argaddr(5, &off);

  if (addr != 0 || off != 0 || len == 0 || len > TRAPFRAME)
    return -1;
  if (prot == 0 || (prot & ~(PROT_READ | PROT_WRITE)) != 0)
    return -1;
  if (flags != MAP_SHARED && flags != MAP_PRIVATE)
    return -1;
  if (fd < 0 || fd >= NOFILE || (f = p->ofile[fd]) == 0)
    return -1;
  if (f->type != FD_INODE || !f->readable)
    return -1;
  // a shared writable mapping needs a file that is open for writing.
  if ((prot & PROT_WRITE) && flags == MAP_SHARED && !f->writable)
    return -1;

  len = PGROUNDUP(len);

  // pick a free slot, and place the mapping just below the lowest one.
  for (i = 0; i < NVMA; i++) {
    if (p->vmas[i].used) {
      if (p->vmas[i].addr < top)
        top = p->vmas[i].addr;
    } else if (v == 0) {
      v = &p->vmas[i];
    }
  }
  if (v == 0)
    return -1; // no free slot
  if (top < len || top - len < PGROUNDUP(p->sz) + PGSIZE)
    return -1; // would run into the heap

  v->used = 1;
  v->addr = top - len;
  v->len = len;
  v->off = 0;
  v->prot = prot;
  v->flags = flags;
  v->f = filedup(f); // keeps the file alive even after close(fd)
  return v->addr;
}

// int munmap(void *addr, uint64 length)
// Supports unmapping a whole region, or cutting from its start or end.
uint64
sys_munmap(void)
{
  uint64 addr, len;
  struct proc *p = myproc();
  struct vma *v;

  argaddr(0, &addr);
  argaddr(1, &len);
  if (len == 0 || addr % PGSIZE != 0 || addr + len < addr)
    return -1;
  len = PGROUNDUP(len);

  v = vma_find(p, addr);
  if (v == 0 || addr + len > v->addr + v->len)
    return -1;
  if (addr != v->addr && addr + len != v->addr + v->len)
    return -1; // a hole in the middle is not supported

  vma_unmap_pages(v, p->pagetable, addr, len);

  if (addr == v->addr) {
    v->addr += len;
    v->off += len;
  }
  v->len -= len;
  if (v->len == 0) {
    fileclose(v->f);
    v->f = 0;
    v->used = 0;
  }
  return 0;
}

// Called from vmfault() for an address above p->sz.
// If va is inside a mapping: allocate a page, fill it from the file, map it.
// Returns the physical address, or 0 if va is not mapped / out of memory.
uint64
vma_fault(struct proc *p, pagetable_t pagetable, uint64 va)
{
  struct vma *v = vma_find(p, va);
  struct inode *ip;
  uint64 mem;
  int perm, n, held;

  if (v == 0)
    return 0;
  va = PGROUNDDOWN(va);
  if (ismapped(pagetable, va))
    return 0; // page is there: this is a real permission error

  if ((mem = (uint64)kalloc()) == 0)
    return 0;
  memset((void *)mem, 0, PGSIZE); // the tail past end-of-file stays zero

  ip = v->f->ip;
  held = holdingsleep(&ip->lock); // read() into a map of the same file
  if (!held)
    ilock(ip);
  n = readi(ip, 0, mem, v->off + (va - v->addr), PGSIZE);
  if (!held)
    iunlock(ip);
  if (n < 0) {
    kfree((void *)mem);
    return 0;
  }

  perm = PTE_U | PTE_R; // RISC-V does not allow write without read
  if (v->prot & PROT_WRITE)
    perm |= PTE_W;
  if (mappages(pagetable, va, PGSIZE, mem, perm) != 0) {
    kfree((void *)mem);
    return 0;
  }
  return mem;
}

// unmap every mapping of p (with write-back), e.g. at exit or exec.
void
vma_free_all(struct proc *p, pagetable_t pagetable)
{
  for (int i = 0; i < NVMA; i++) {
    struct vma *v = &p->vmas[i];
    if (!v->used)
      continue;
    vma_unmap_pages(v, pagetable, v->addr, v->len);
    fileclose(v->f);
    v->f = 0;
    v->used = 0;
  }
}

// fork: the child gets the same mappings; its pages load on first touch.
void
vma_fork(struct proc *p, struct proc *np)
{
  for (int i = 0; i < NVMA; i++) {
    if (p->vmas[i].used) {
      np->vmas[i] = p->vmas[i];
      np->vmas[i].f = filedup(p->vmas[i].f);
    }
  }
}