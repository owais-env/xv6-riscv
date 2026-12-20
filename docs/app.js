"use strict";
const $ = (id) => document.getElementById(id);
const fmt = (n) => n.toLocaleString("en-US");

/* ================= Module 1: lazy allocation =================
   Model of kernel/vm.c vmfault(): 1024-page (4 MB) lazy region.
   status: 0 = unmapped, 1 = faulted in, 2 = prefetched.     */
const LAZY_PAGES = 1024, LAZY_LIMIT_PAGES = 128; // 512 KB
let lazy = null;
function lazyReset() {
  lazy = { pages: new Uint8Array(LAZY_PAGES), faults: 0, prefetched: 0,
           fa: lazy ? lazy.fa : 1, limit: $("lazy-limit").checked, killed: false };
  lazyRender("sbrklazy(4 MB) returned instantly. Virtual size grew by 4,096 KB; physical memory used: 0 KB.");
}
function lazyResident() { let n = 0; for (const s of lazy.pages) if (s) n++; return n; }
function lazyTouch(i) {
  if (lazy.killed || lazy.pages[i]) return false;
  if (lazy.limit && lazyResident() >= LAZY_LIMIT_PAGES) { lazy.killed = true; return false; }
  lazy.pages[i] = 1; lazy.faults++;
  for (let j = 1; j < lazy.fa; j++) {           // E2: fault-around
    const nva = i + j;
    if (nva >= LAZY_PAGES || lazy.pages[nva]) continue;
    if (lazy.limit && lazyResident() >= LAZY_LIMIT_PAGES) break;
    lazy.pages[nva] = 2; lazy.prefetched++;
  }
  return true;
}
function lazyRender(msg, bad) {
  const grid = $("lazy-grid");
  for (let i = 0; i < LAZY_PAGES; i++) {
    const b = grid.children[i];
    b.className = lazy.pages[i] === 1 ? "touched" : lazy.pages[i] === 2 ? "prefetched" : "";
  }
  const res = lazyResident();
  $("lazy-resident").textContent = fmt(res);
  $("lazy-ram").textContent = fmt(res * 4) + " KB";
  $("lazy-faults").textContent = fmt(lazy.faults);
  $("lazy-prefetched").textContent = fmt(lazy.prefetched);
  $("lazy-saved").textContent = fmt(4096 - res * 4) + " KB";
  if (msg) { const log = $("lazy-log"); log.textContent = msg; log.classList.toggle("is-bad", !!bad); }
}
function lazyPattern(indices, label) {
  let touched = 0;
  for (const i of indices) { if (lazyTouch(i)) touched++; if (lazy.killed) break; }
  if (lazy.killed) {
    lazyRender("Memory limit hit: vmfault() refused the page at 512 KB resident and the process was stopped. " +
               "That is E3 working — lazyextras prints \"child was stopped at the limit: OK\".", true);
  } else {
    lazyRender(label + " — " + fmt(lazy.faults) + " faults, " + fmt(lazy.prefetched) +
               " pages prefetched, " + fmt(lazyResident()) + " of 1,024 pages resident (" +
               fmt(lazyResident() * 4) + " KB of RAM for a 4,096 KB region).");
  }
}
(function initLazy() {
  const grid = $("lazy-grid");
  for (let i = 0; i < LAZY_PAGES; i++) {
    const b = document.createElement("button");
    b.type = "button"; b.title = "page " + i + " — click to touch";
    b.setAttribute("aria-label", "Touch page " + i);
    b.addEventListener("click", () => {
      const before = lazy.faults;
      lazyTouch(i);
      if (lazy.killed) lazyRender("Memory limit hit: vmfault() refused page " + i +
        " and the process was stopped (E3). Reset or turn the limit off.", true);
      else if (lazy.faults > before) lazyRender("Page " + i + " faulted in" +
        (lazy.fa > 1 ? ", plus up to " + (lazy.fa - 1) + " prefetched neighbours (fault-around)" : "") +
        ". Resident: " + fmt(lazyResident()) + " pages.");
      else lazyRender("Page " + i + " was already resident — no fault, no cost.");
    });
    grid.appendChild(b);
  }
  document.querySelectorAll(".lazy-fa").forEach((btn) => btn.addEventListener("click", () => {
    document.querySelectorAll(".lazy-fa").forEach((x) => x.classList.remove("is-active"));
    btn.classList.add("is-active");
    lazy.fa = Number(btn.dataset.fa);
    lazyReset();
    lazyRender("setfaultaround(" + lazy.fa + ") — each fault now maps " + lazy.fa +
               " page" + (lazy.fa > 1 ? "s" : "") + ". Run an access pattern to compare.");
  }));
  $("lazy-limit").addEventListener("change", () => {
    lazyReset();
    lazyRender($("lazy-limit").checked
      ? "setmemlimit(512 KB) — the process may hold at most 128 resident pages. Touch pages until it is stopped."
      : "Memory limit off. The full 4 MB region can become resident.");
  });
  $("lazy-seq").addEventListener("click", () =>
    lazyPattern(Array.from({length: 64}, (_, i) => i), "Touched 64 sequential pages"));
  $("lazy-sparse").addEventListener("click", () =>
    lazyPattern(Array.from({length: 64}, (_, i) => i * 16), "Touched every 16th page (64 touches spread over 4 MB)"));
  $("lazy-100").addEventListener("click", () =>
    lazyPattern(Array.from({length: 100}, (_, i) => i), "Touched the first 100 pages (like lazydemo)"));
  $("lazy-all").addEventListener("click", () =>
    lazyPattern(Array.from({length: LAZY_PAGES}, (_, i) => i), "Touched all 1,024 pages"));
  $("lazy-reset").addEventListener("click", lazyReset);
  lazyReset();
})();

/* ================= Module 2: copy-on-write =================
   64 visual pages. state per side: private / shared / copied / empty */
const COW_PAGES = 64;
let cow = null;
function cowReset() {
  cow = { forked: false, childAlive: false, copiedKB: 0,
          parent: Array(COW_PAGES).fill("private"), child: Array(COW_PAGES).fill("empty") };
  cowRender("Parent owns 64 writable pages. Press fork() — watch how little memory it uses.");
}
function cowRender(msg) {
  const draw = (el, arr) => { el.innerHTML = arr.map((s) => '<i class="' + s + '"></i>').join(""); };
  draw($("cow-parent"), cow.parent); draw($("cow-child"), cow.child);
  const shared = cow.parent.filter((s) => s === "shared").length;
  const childPrivate = cow.child.filter((s) => s === "private" || s === "copied").length;
  $("cow-phys").textContent = fmt(COW_PAGES + childPrivate);
  $("cow-shared").textContent = fmt(shared);
  $("cow-copied").textContent = fmt(cow.copiedKB) + " KB";
  $("cow-saved").textContent = cow.forked ? fmt(COW_PAGES * 4 - cow.copiedKB) + " KB" : "0 KB";
  $("cow-fork").disabled = cow.forked;
  $("cow-child-write").disabled = !cow.childAlive;
  $("cow-parent-write").disabled = !cow.forked;
  $("cow-exit").disabled = !cow.childAlive;
  if (msg) $("cow-log").textContent = msg;
}
$("cow-fork").addEventListener("click", () => {
  cow.forked = cow.childAlive = true;
  cow.parent = Array(COW_PAGES).fill("shared");
  cow.child = Array(COW_PAGES).fill("shared");
  cowRender("fork() done: 0 pages copied. Both page tables point at the same 64 physical pages, " +
            "now read-only + PTE_COW with refcount 2. In cowtest, forking 4 MB costs 36 KB of page tables.");
});
$("cow-child-write").addEventListener("click", () => {
  let n = 0;
  for (let i = 0; i < 10; i++) if (cow.child[i] === "shared") { cow.child[i] = "copied"; n++; }
  cow.copiedKB += n * 4;
  cowRender("Child wrote 10 pages: 10 write faults, 10 private copies (40 KB) — the other 54 pages are still shared. " +
            "Parent's data is untouched. Exactly what cowtest test 2 measures.");
});
$("cow-parent-write").addEventListener("click", () => {
  const i = cow.parent.findIndex((s, idx) => s === "shared" && cow.child[idx] === "shared");
  if (i >= 0 && cow.childAlive) {
    cow.parent[i] = "copied"; cow.copiedKB += 4;
    cowRender("Parent wrote shared page " + i + ": same rule — parent gets its own copy (4 KB), child keeps the original.");
  } else {
    cowRender("No shared pages left with the child, so the parent writes directly — refcount is 1 and cowfault() just restores PTE_W, no copy.");
  }
});
$("cow-exit").addEventListener("click", () => {
  cow.childAlive = false;
  cow.child = Array(COW_PAGES).fill("empty");
  cow.parent = cow.parent.map((s) => (s === "shared" ? "private" : s));
  cowRender("Child exited: its private copies were freed and shared refcounts dropped back to 1. " +
            "The parent's pages are writable again with no copying. cowtest forks 20 children and checks that free memory returns exactly.");
});
$("cow-reset").addEventListener("click", cowReset);
cowReset();

/* ================= Module 3a: mmap ================= */
let mm = null;
function mmapReset() {
  mm = { mode: mm ? mm.mode : "shared", mapped: false, unmapped: false,
         file: ["a", "b", "c"], mem: [null, null, null], dirty: false };
  mmapRender("The file exists on disk. Nothing is mapped yet — press mmap(fd).");
}
function mmapRender(msg) {
  $("mmap-file").innerHTML = mm.file.map((ch, i) =>
    '<div class="file-page' + (mm.unmapped && mm.mode === "shared" && i === 0 && ch === "X" ? " written" : "") +
    '"><span class="ch">' + ch + '</span><span class="cap">file page ' + (i + 1) + "</span></div>").join("");
  $("mmap-mem").innerHTML = mm.mem.map((ch, i) => {
    if (!mm.mapped) return '<div class="file-page"><span class="ch">·</span><span class="cap">not mapped</span></div>';
    if (ch === null) return '<div class="file-page"><span class="ch">?</span><span class="cap">VMA only, not loaded</span></div>';
    return '<div class="file-page loaded' + (i === 0 && mm.dirty ? " dirty" : "") +
           '"><span class="ch">' + ch + '</span><span class="cap">resident' +
           (i === 0 && mm.dirty ? ", dirty" : "") + "</span></div>";
  }).join("");
  $("mmap-arrow").textContent = mm.mapped
    ? (mm.mode === "shared" ? "MAP_SHARED →" : "MAP_PRIVATE →") : "no mapping";
  $("mmap-vma").innerHTML = mm.mapped
    ? "<tr><td>addr</td><td>below TRAPFRAME</td></tr><tr><td>len</td><td>12 KB</td></tr>" +
      "<tr><td>prot</td><td>READ|WRITE</td></tr><tr><td>flags</td><td>" +
      (mm.mode === "shared" ? "MAP_SHARED" : "MAP_PRIVATE") +
      "</td></tr><tr><td>file</td><td>held by VMA</td></tr>"
    : "<tr><td>used</td><td>0</td></tr>";
  const loaded = mm.mem.filter((c) => c !== null).length;
  $("mmap-loaded").textContent = loaded + " / 3";
  $("mmap-ram").textContent = fmt(loaded * 4) + " KB";
  $("mmap-file-state").textContent = mm.file.join(" ");
  $("mmap-map").disabled = mm.mapped;
  $("mmap-touch").disabled = !mm.mapped;
  $("mmap-write").disabled = !mm.mapped;
  $("mmap-unmap").disabled = !mm.mapped;
  if (msg) $("mmap-log").textContent = msg;
}
document.querySelectorAll(".mmap-mode").forEach((btn) => btn.addEventListener("click", () => {
  document.querySelectorAll(".mmap-mode").forEach((x) => x.classList.remove("is-active"));
  btn.classList.add("is-active");
  mm.mode = btn.dataset.mode; mmapReset();
  mmapRender((mm.mode === "shared" ? "MAP_SHARED" : "MAP_PRIVATE") +
             " selected. Run the same four steps and watch the file at the end.");
}));
$("mmap-map").addEventListener("click", () => {
  mm.mapped = true; mm.unmapped = false;
  mmapRender("mmap() returned an address and recorded a VMA — 0 pages loaded, 0 KB of RAM, nothing read from disk. " +
             "close(fd) now would be harmless: the VMA holds its own file reference.");
});
$("mmap-touch").addEventListener("click", () => {
  if (mm.mem[1] === null) {
    mm.mem[1] = mm.file[1];
    mmapRender("Read page 2: one fault, vma_fault() loaded just that page from the file ('b'). " +
               "mmaptest test 2 checks this costs exactly 4 KB.");
  } else mmapRender("Page 2 is already resident — reading it again costs nothing.");
});
$("mmap-write").addEventListener("click", () => {
  if (mm.mem[0] === null) mm.mem[0] = mm.file[0];
  mm.mem[0] = "X"; mm.dirty = true;
  mmapRender("Wrote 'X' into page 1. It lives in memory now" +
             (mm.mode === "shared" ? " — and because this is MAP_SHARED, munmap() will write it back to the file."
                                   : " — but this is MAP_PRIVATE, so it will never reach the file."));
});
$("mmap-unmap").addEventListener("click", () => {
  const wasDirty = mm.dirty;
  if (mm.mode === "shared" && wasDirty) mm.file[0] = "X";
  mm.mapped = false; mm.unmapped = true; mm.mem = [null, null, null]; mm.dirty = false;
  mmapRender(mm.mode === "shared"
    ? (wasDirty ? "munmap() wrote the dirty page back: the file now starts with 'X'. Shared writes reach the file — mmaptest test 3."
                : "munmap() done. Nothing was dirty, so the file is unchanged and all pages are freed.")
    : "munmap() done. The private 'X' was discarded; the file still starts with 'a'. Private writes stay in memory — mmaptest test 4.");
});
$("mmap-reset").addEventListener("click", mmapReset);
mmapReset();

/* ================= Module 3b: superpages ================= */
const SUPER_POOL = 8, SUPER_MAX = 4;
let sup = { held: 0 };
function superRender(msg) {
  $("super-pool").innerHTML = Array.from({length: SUPER_POOL}, (_, i) =>
    '<div class="pool-slot' + (i < sup.held ? " held" : "") + '"><b>2 MB</b><span>' +
    (i < sup.held ? "held by process" : "free") + "</span></div>").join("");
  $("super-held").textContent = sup.held + " / " + SUPER_MAX;
  $("super-free-count").textContent = SUPER_POOL - sup.held;
  $("super-ptlevel").textContent = sup.held ? "1" : "—";
  $("super-free").disabled = sup.held === 0;
  if (msg) $("super-log").textContent = msg;
}
$("super-alloc").addEventListener("click", () => {
  if (sup.held >= SUPER_MAX) {
    superRender("superalloc() returned -1: per-process limit of 4 superpages reached (supertest test 8), " +
                "even though the pool still has free slots.");
    return;
  }
  sup.held++;
  superRender("superalloc() mapped a zeroed 2 MB superpage at 0x" +
              (0x40000000 + (sup.held - 1) * 0x200000).toString(16) +
              " with one level-1 leaf PTE. ptlevel() = 1 for every address inside it.");
});
$("super-free").addEventListener("click", () => {
  sup.held--;
  superRender("superfree() removed the level-1 entry and returned the 2 MB block to the pool. " +
              "ptlevel() on that address is now -1 (unmapped); a second free would be rejected.");
});
$("super-reset").addEventListener("click", () => { sup.held = 0;
  superRender("Pool full: 8 free superpages. Allocate one — it arrives zero-filled and 2 MB-aligned."); });
superRender();

/* page-table walk diagram */
function walkRender(mode) {
  const box = (t, s, cls) => '<div class="walk-box ' + (cls || "") + '"><b>' + t + "</b><span>" + s + "</span></div>";
  const arrow = '<span class="walk-arrow">→</span>';
  if (mode === "normal") {
    $("walk").innerHTML = box("L2 table", "512 entries") + arrow + box("L1 table", "512 entries") +
      arrow + box("L0 table", "512 PTEs") + arrow + box("4 KB page", "leaf", "leaf");
    $("walk-note").textContent = "A 4 KB page needs all three levels: L2 → L1 → L0 leaf. " +
      "Mapping 2 MB this way takes 512 leaf PTEs plus the L0 table page itself, and up to 512 TLB entries.";
  } else {
    $("walk").innerHTML = box("L2 table", "512 entries") + arrow +
      box("L1 leaf PTE", "PTE_SUPER set", "leaf") + arrow + box("2 MB superpage", "one entry, one TLB slot", "leaf") +
      arrow + box("L0 table", "does not exist", "dim");
    $("walk-note").textContent = "A superpage stops at level 1: the entry itself is the leaf. " +
      "One PTE and one TLB entry cover the full 2 MB — that is the whole point of ARCH-3.";
  }
}
document.querySelectorAll(".walk-mode").forEach((btn) => btn.addEventListener("click", () => {
  document.querySelectorAll(".walk-mode").forEach((x) => x.classList.remove("is-active"));
  btn.classList.add("is-active"); walkRender(btn.dataset.walk);
}));
walkRender("normal");

/* ================= terminal ================= */
const TERMINAL = {
  lazydemo: {
    note: "Real output captured from a QEMU run of this repository. Eager sbrk drops free memory by 8,208 KB; sbrklazy changes nothing until pages are touched.",
    out: [
      "$ lazydemo",
      "start                 : free=113572 KB virt=16 KB resident=4 pages faults=0",
      "after sbrk 8MB (eager): free=105364 KB virt=8208 KB resident=2052 pages faults=0",
      "after sbrklazy 8MB    : free=105364 KB virt=16400 KB resident=2052 pages faults=0",
      "after touching 100 pg : free=104964 KB virt=16400 KB resident=2152 pages faults=100"
    ].join("\n")
  },
  lazyextras: {
    note: "Real QEMU output. Sequential access with fault-around 16 needs only 64 faults for 1,024 pages; sparse access with fault-around 16 still ends with all 1,028 pages resident — prefetching waste, measured.",
    out: [
      "$ lazyextras",
      "--- E2: fault-around (sequential, then sparse access) ---",
      "faultaround=1 stride=1: faults=1024 prefetched=0 resident=1028",
      "faultaround=4 stride=1: faults=256 prefetched=768 resident=1028",
      "faultaround=16 stride=1: faults=64 prefetched=960 resident=1028",
      "faultaround=1 stride=16: faults=64 prefetched=0 resident=68",
      "faultaround=4 stride=16: faults=64 prefetched=192 resident=260",
      "faultaround=16 stride=16: faults=64 prefetched=960 resident=1028",
      "--- E3: memory limit ---",
      "child was stopped at the limit: OK"
    ].join("\n")
  },
  cowtest: {
    note: "Real QEMU output. Forking the 4 MB process used 36 KB (page tables only); writing 10 pages copied exactly 40 KB.",
    out: [
      "$ cowtest",
      "fork of a 4 MB process used 36 KB",
      "test1 fork shares memory: OK",
      "child wrote 10 pages and copied 40 KB (expect about 40)",
      "test2a child copies only written pages: OK",
      "test2b parent data unchanged: OK",
      "test3a child read() into shared page: OK",
      "test3b parent page unchanged: OK",
      "memory not returned after 20 children: 0 KB",
      "test4 no leak: OK",
      "cowtest: ALL TESTS PASSED"
    ].join("\n")
  },
  mmaptest: {
    note: "Real QEMU output — all 8 mmap tests pass, including touching 1 of 3 mapped pages allocating exactly 4 KB.",
    out: [
      "$ mmaptest",
      "test1 mmap returns an address: OK",
      "test1 file contents visible through memory: OK",
      "test1 munmap: OK",
      "mapped 3 pages, touched 1: allocated 4 KB (expect 4)",
      "test2 only the touched page loaded: OK",
      "test3 munmap: OK",
      "test3 shared write reaches the file: OK",
      "test4 private write does not reach the file: OK",
      "test5 shared write map of read-only fd rejected: OK",
      "test6 child reads mapping after fork: OK",
      "test7 read() into a mapped page: OK",
      "memory not returned after exit with mapping: 0 KB",
      "test8 no leak after exit with live mapping: OK",
      "mmaptest: ALL TESTS PASSED"
    ].join("\n")
  },
  supertest: {
    note: "Real QEMU output — all 10 superpage tests pass. 2 MB costs 2,052 KB of normal RAM with 4 KB pages, and 0 KB (plus one pool superpage) with a superpage.",
    out: [
      "$ supertest",
      "test1 superalloc returns an address: OK",
      "test1 address is 2 MB aligned: OK",
      "test1 one superpage taken from the pool: OK",
      "test1 superpage is zero filled: OK",
      "test2 normal page is a level-0 (4 KB) mapping: OK",
      "test2 all 512 pages of the superpage use ONE level-1 entry: OK",
      "test3 read/write all 2 MB: OK",
      "2 MB with normal pages: 2052 KB of RAM (data + page table), 512 PTEs",
      "test4 mapping is gone after superfree: OK",
      "2 MB with a superpage:  0 KB of normal RAM + 1 pool superpage, 1 PTE",
      "test4 superpage needs no data pages from normal RAM: OK",
      "test4 reused superpage was cleared: OK",
      "test5 read()/write() through a superpage buffer: OK",
      "test6 child got its own copy of the superpage: OK",
      "test6 parent unchanged, pool restored: OK",
      "test7 superfree: OK",
      "test7 double free rejected: OK",
      "test7 pool restored: OK",
      "allocated 4 superpages in one process",
      "test8 per-process limit (4) enforced: OK",
      "test9 exit returns superpages and page tables: OK",
      "test10 exec returns superpages: OK",
      "supertest: ALL TESTS PASSED"
    ].join("\n")
  }
};
function termRender(name) {
  $("terminal-out").textContent = TERMINAL[name].out;
  $("terminal-note").textContent = TERMINAL[name].note;
}
document.querySelectorAll(".term-tab").forEach((btn) => btn.addEventListener("click", () => {
  document.querySelectorAll(".term-tab").forEach((x) => x.classList.remove("is-active"));
  btn.classList.add("is-active"); termRender(btn.dataset.term);
}));
termRender("lazydemo");

/* ================= guided professor demo =================
   Each step scrolls to a module, performs the action, and shows
   the one sentence to say out loud. */
const TOUR = [
  { target: "top", title: "Introduction",
    say: "Sir, I worked on memory management in the xv6 kernel. I added three things: lazy allocation, copy-on-write fork, and mmap with superpages. This page visualizes each one, and the numbers are from actually running the kernel in QEMU.",
    point: "Point at the three module names in the first paragraph. Then press Next.",
    run() {} },
  { target: "lazy", title: "Module 1 — Lazy allocation",
    say: "Normally, when a process asks for memory, the kernel gives physical pages immediately, even if the process never uses them. In lazy allocation, sbrklazy only increases the virtual size. No physical page is given. Here the process asked for 4 MB, but I touched only 100 pages, so only 100 pages exist in RAM. The rest cost zero.",
    point: "Point at: resident pages = 100, RAM used = 400 KB, saved vs eager = 3,696 KB.",
    run() {
      document.querySelector('[data-fa="1"]').click();
      $("lazy-limit").checked = false;
      $("lazy-100").click();
    } },
  { target: "lazy", title: "Lazy extras — fault-around",
    say: "My extra feature is fault-around. When one page faults, the kernel also maps the next 15 pages, because programs usually access memory in order. Now the process touches every 16th page, so prefetching wastes memory — all 1,024 pages became resident. This shows fault-around is good for sequential access but bad for sparse access, and I measured both.",
    point: "Point at: faults = 64, prefetched = 960, resident = 1,024. The whole grid is filled.",
    run() {
      document.querySelector('[data-fa="16"]').click();
      $("lazy-sparse").click();
    } },
  { target: "cow", title: "Module 2 — Copy-on-write fork",
    say: "In normal fork, the kernel copies all the parent's memory to the child, which is slow and wasteful. In copy-on-write, parent and child share the same physical pages. The pages are marked read-only, and a reference count is kept. I just pressed fork — zero pages were copied.",
    point: "Point at: physical pages = 64 (same as before fork), copied = 0 KB. In the real test, forking 4 MB used only 36 KB.",
    run() { cowReset(); $("cow-fork").click(); } },
  { target: "cow", title: "Copy-on-write — the write",
    say: "Now the child writes to 10 pages. Only those 10 pages are copied, because writing to a shared read-only page causes a fault, and the kernel makes a private copy at that moment. The parent's data is not changed. So we copy only what is written, not everything.",
    point: "Point at the 10 green pages in the child row, and copied = 40 KB.",
    run() { if (!$("cow-child-write").disabled) $("cow-child-write").click(); } },
  { target: "mmap", title: "Module 3 — mmap",
    say: "mmap maps a file directly into the process's memory, so the process reads the file like an array. The kernel only records the region, called a VMA. Pages are loaded from the file only when touched. Here the file has 3 pages, I read page 2, so only that one page was loaded — 4 KB.",
    point: "Point at: pages loaded = 1 / 3, RAM = 4 KB, and the VMA table on the right.",
    run() {
      document.querySelector('[data-mode="shared"]').click();
      $("mmap-map").click();
      $("mmap-touch").click();
    } },
  { target: "mmap", title: "mmap — shared write-back",
    say: "This is MAP_SHARED, so when the process writes X into memory and calls munmap, the kernel writes it back to the file. You can see the file now starts with X. With MAP_PRIVATE, the write would stay in memory and the file would not change. Both cases are tested.",
    point: "Point at the file on the left: it now shows X b c.",
    run() { $("mmap-write").click(); $("mmap-unmap").click(); } },
  { target: "super", title: "Superpages — 2 MB pages",
    say: "Normally one page-table entry covers 4 KB, so 2 MB needs 512 entries. A superpage is one level-1 entry that covers the full 2 MB. This means fewer page-table entries and less TLB pressure. In my test, 2 MB with normal pages cost 2,052 KB of RAM, and with a superpage it cost zero KB of normal RAM.",
    point: "Point at the walk diagram (L1 leaf, no L0 table) and the pool: 1 superpage held, ptlevel = 1.",
    run() {
      document.querySelector('[data-walk="super"]').click();
      sup.held = 0; superRender();
      $("super-alloc").click();
    } },
  { target: "terminal", title: "Proof — real test output",
    say: "Finally, this is the real output from running my test programs in QEMU. cowtest, mmaptest and supertest all pass, including checking that no memory is leaked. The same programs can be run with make qemu. Thank you, Sir — I am ready for questions.",
    point: "Show the cowtest tab, then click mmaptest and supertest tabs if the professor wants to see them.",
    run() { document.querySelector('[data-term="cowtest"]').click(); } }
];
let tourAt = -1;
function tourShow(i) {
  tourAt = Math.max(0, Math.min(TOUR.length - 1, i));
  const step = TOUR[tourAt];
  step.run();
  $("tour-step").textContent = "Step " + (tourAt + 1) + " of " + TOUR.length;
  $("tour-title").textContent = step.title;
  $("tour-say").textContent = "\u201C" + step.say + "\u201D";
  $("tour-point").textContent = step.point;
  $("tour-back").disabled = tourAt === 0;
  $("tour-next").textContent = tourAt === TOUR.length - 1 ? "Finish" : "Next";
  const el = document.getElementById(step.target);
  if (el && el.scrollIntoView) el.scrollIntoView({ behavior: "smooth", block: "start" });
}
function tourEnd() {
  $("tour").hidden = true;
  document.body.classList.remove("touring");
  tourAt = -1;
}
$("tour-start").addEventListener("click", () => {
  $("tour").hidden = false;
  document.body.classList.add("touring");
  tourShow(0);
});
$("tour-next").addEventListener("click", () => {
  if (tourAt >= TOUR.length - 1) tourEnd(); else tourShow(tourAt + 1);
});
$("tour-back").addEventListener("click", () => tourShow(tourAt - 1));
$("tour-exit").addEventListener("click", tourEnd);
