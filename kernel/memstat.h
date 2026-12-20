struct memstat {
  uint64 free_bytes;     // free physical memory in the system
  uint64 virt_bytes;     // process virtual size (p->sz)
  uint64 resident_pages; // pages actually allocated and mapped
  uint64 lazy_faults;    // page faults handled by vmfault()
  uint64 prefetched;     // extra pages mapped by fault-around
  uint64 free_superpages; // free 2 MB superpages in the pool
};