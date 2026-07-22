#include "param.h"
#include "types.h"
#include "memlayout.h"
#include "elf.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
// update-by-Ye: mmap 实验所需头文件（VMA、文件、权限宏、进程结构）
#include "spinlock.h"
#include "sleeplock.h"
#include "file.h"
#include "fcntl.h"
#include "proc.h"

/*
 * the kernel's page table.
 */
pagetable_t kernel_pagetable;

extern char etext[];  // kernel.ld sets this to end of kernel code.

extern char trampoline[]; // trampoline.S

// Make a direct-map page table for the kernel.
pagetable_t
kvmmake(void)
{
  pagetable_t kpgtbl;

  kpgtbl = (pagetable_t) kalloc();
  memset(kpgtbl, 0, PGSIZE);

  // uart registers
  kvmmap(kpgtbl, UART0, UART0, PGSIZE, PTE_R | PTE_W);

  // virtio mmio disk interface
  kvmmap(kpgtbl, VIRTIO0, VIRTIO0, PGSIZE, PTE_R | PTE_W);

  // PLIC
  kvmmap(kpgtbl, PLIC, PLIC, 0x400000, PTE_R | PTE_W);

  // map kernel text executable and read-only.
  kvmmap(kpgtbl, KERNBASE, KERNBASE, (uint64)etext-KERNBASE, PTE_R | PTE_X);

  // map kernel data and the physical RAM we'll make use of.
  kvmmap(kpgtbl, (uint64)etext, (uint64)etext, PHYSTOP-(uint64)etext, PTE_R | PTE_W);

  // map the trampoline for trap entry/exit to
  // the highest virtual address in the kernel.
  kvmmap(kpgtbl, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);

  // map kernel stacks
  proc_mapstacks(kpgtbl);
  
  return kpgtbl;
}

// Initialize the one kernel_pagetable
void
kvminit(void)
{
  kernel_pagetable = kvmmake();
}

// Switch h/w page table register to the kernel's page table,
// and enable paging.
void
kvminithart()
{
  w_satp(MAKE_SATP(kernel_pagetable));
  sfence_vma();
}

// Return the address of the PTE in page table pagetable
// that corresponds to virtual address va.  If alloc!=0,
// create any required page-table pages.
//
// The risc-v Sv39 scheme has three levels of page-table
// pages. A page-table page contains 512 64-bit PTEs.
// A 64-bit virtual address is split into five fields:
//   39..63 -- must be zero.
//   30..38 -- 9 bits of level-2 index.
//   21..29 -- 9 bits of level-1 index.
//   12..20 -- 9 bits of level-0 index.
//    0..11 -- 12 bits of byte offset within the page.
pte_t *
walk(pagetable_t pagetable, uint64 va, int alloc)
{
  if(va >= MAXVA)
    panic("walk");

  for(int level = 2; level > 0; level--) {
    pte_t *pte = &pagetable[PX(level, va)];
    if(*pte & PTE_V) {
      pagetable = (pagetable_t)PTE2PA(*pte);
    } else {
      if(!alloc || (pagetable = (pde_t*)kalloc()) == 0)
        return 0;
      memset(pagetable, 0, PGSIZE);
      *pte = PA2PTE(pagetable) | PTE_V;
    }
  }
  return &pagetable[PX(0, va)];
}

// Look up a virtual address, return the physical address,
// or 0 if not mapped.
// Can only be used to look up user pages.
uint64
walkaddr(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  uint64 pa;

  if(va >= MAXVA)
    return 0;

  pte = walk(pagetable, va, 0);
  if(pte == 0)
    return 0;
  if((*pte & PTE_V) == 0)
    return 0;
  if((*pte & PTE_U) == 0)
    return 0;
  pa = PTE2PA(*pte);
  return pa;
}

// add a mapping to the kernel page table.
// only used when booting.
// does not flush TLB or enable paging.
void
kvmmap(pagetable_t kpgtbl, uint64 va, uint64 pa, uint64 sz, int perm)
{
  if(mappages(kpgtbl, va, sz, pa, perm) != 0)
    panic("kvmmap");
}

// Create PTEs for virtual addresses starting at va that refer to
// physical addresses starting at pa. va and size might not
// be page-aligned. Returns 0 on success, -1 if walk() couldn't
// allocate a needed page-table page.
int
mappages(pagetable_t pagetable, uint64 va, uint64 size, uint64 pa, int perm)
{
  uint64 a, last;
  pte_t *pte;

  if(size == 0)
    panic("mappages: size");
  
  a = PGROUNDDOWN(va);
  last = PGROUNDDOWN(va + size - 1);
  for(;;){
    if((pte = walk(pagetable, a, 1)) == 0)
      return -1;
    if(*pte & PTE_V)
      panic("mappages: remap");
    *pte = PA2PTE(pa) | perm | PTE_V;
    if(a == last)
      break;
    a += PGSIZE;
    pa += PGSIZE;
  }
  return 0;
}

// Remove npages of mappings starting from va. va must be
// page-aligned. The mappings must exist.
// Optionally free the physical memory.
void
uvmunmap(pagetable_t pagetable, uint64 va, uint64 npages, int do_free)
{
  uint64 a;
  pte_t *pte;

  if((va % PGSIZE) != 0)
    panic("uvmunmap: not aligned");

  for(a = va; a < va + npages*PGSIZE; a += PGSIZE){
    if((pte = walk(pagetable, a, 0)) == 0)
      panic("uvmunmap: walk");
    if((*pte & PTE_V) == 0)
      panic("uvmunmap: not mapped");
    if(PTE_FLAGS(*pte) == PTE_V)
      panic("uvmunmap: not a leaf");
    if(do_free){
      uint64 pa = PTE2PA(*pte);
      kfree((void*)pa);
    }
    *pte = 0;
  }
}

// create an empty user page table.
// returns 0 if out of memory.
pagetable_t
uvmcreate()
{
  pagetable_t pagetable;
  pagetable = (pagetable_t) kalloc();
  if(pagetable == 0)
    return 0;
  memset(pagetable, 0, PGSIZE);
  return pagetable;
}

// Load the user initcode into address 0 of pagetable,
// for the very first process.
// sz must be less than a page.
void
uvminit(pagetable_t pagetable, uchar *src, uint sz)
{
  char *mem;

  if(sz >= PGSIZE)
    panic("inituvm: more than a page");
  mem = kalloc();
  memset(mem, 0, PGSIZE);
  mappages(pagetable, 0, PGSIZE, (uint64)mem, PTE_W|PTE_R|PTE_X|PTE_U);
  memmove(mem, src, sz);
}

// Allocate PTEs and physical memory to grow process from oldsz to
// newsz, which need not be page aligned.  Returns new size or 0 on error.
uint64
uvmalloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz)
{
  char *mem;
  uint64 a;

  if(newsz < oldsz)
    return oldsz;

  oldsz = PGROUNDUP(oldsz);
  for(a = oldsz; a < newsz; a += PGSIZE){
    mem = kalloc();
    if(mem == 0){
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    memset(mem, 0, PGSIZE);
    if(mappages(pagetable, a, PGSIZE, (uint64)mem, PTE_W|PTE_X|PTE_R|PTE_U) != 0){
      kfree(mem);
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
  }
  return newsz;
}

// Deallocate user pages to bring the process size from oldsz to
// newsz.  oldsz and newsz need not be page-aligned, nor does newsz
// need to be less than oldsz.  oldsz can be larger than the actual
// process size.  Returns the new process size.
uint64
uvmdealloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz)
{
  if(newsz >= oldsz)
    return oldsz;

  if(PGROUNDUP(newsz) < PGROUNDUP(oldsz)){
    int npages = (PGROUNDUP(oldsz) - PGROUNDUP(newsz)) / PGSIZE;
    uvmunmap(pagetable, PGROUNDUP(newsz), npages, 1);
  }

  return newsz;
}

// Recursively free page-table pages.
// All leaf mappings must already have been removed.
void
freewalk(pagetable_t pagetable)
{
  // there are 2^9 = 512 PTEs in a page table.
  for(int i = 0; i < 512; i++){
    pte_t pte = pagetable[i];
    if((pte & PTE_V) && (pte & (PTE_R|PTE_W|PTE_X)) == 0){
      // this PTE points to a lower-level page table.
      uint64 child = PTE2PA(pte);
      freewalk((pagetable_t)child);
      pagetable[i] = 0;
    } else if(pte & PTE_V){
      panic("freewalk: leaf");
    }
  }
  kfree((void*)pagetable);
}

// Free user memory pages,
// then free page-table pages.
void
uvmfree(pagetable_t pagetable, uint64 sz)
{
  if(sz > 0)
    uvmunmap(pagetable, 0, PGROUNDUP(sz)/PGSIZE, 1);
  freewalk(pagetable);
}

// Given a parent process's page table, copy
// its memory into a child's page table.
// Copies both the page table and the
// physical memory.
// returns 0 on success, -1 on failure.
// frees any allocated pages on failure.
int
uvmcopy(pagetable_t old, pagetable_t new, uint64 sz)
{
  pte_t *pte;
  uint64 pa, i;
  uint flags;
  char *mem;

  for(i = 0; i < sz; i += PGSIZE){
    if((pte = walk(old, i, 0)) == 0)
      panic("uvmcopy: pte should exist");
    if((*pte & PTE_V) == 0)
      panic("uvmcopy: page not present");
    pa = PTE2PA(*pte);
    flags = PTE_FLAGS(*pte);
    if((mem = kalloc()) == 0)
      goto err;
    memmove(mem, (char*)pa, PGSIZE);
    if(mappages(new, i, PGSIZE, (uint64)mem, flags) != 0){
      kfree(mem);
      goto err;
    }
  }
  return 0;

 err:
  uvmunmap(new, 0, i / PGSIZE, 1);
  return -1;
}

// mark a PTE invalid for user access.
// used by exec for the user stack guard page.
void
uvmclear(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  
  pte = walk(pagetable, va, 0);
  if(pte == 0)
    panic("uvmclear");
  *pte &= ~PTE_U;
}

// Copy from kernel to user.
// Copy len bytes from src to virtual address dstva in a given page table.
// Return 0 on success, -1 on error.
int
copyout(pagetable_t pagetable, uint64 dstva, char *src, uint64 len)
{
  uint64 n, va0, pa0;

  while(len > 0){
    va0 = PGROUNDDOWN(dstva);
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0)
      return -1;
    n = PGSIZE - (dstva - va0);
    if(n > len)
      n = len;
    memmove((void *)(pa0 + (dstva - va0)), src, n);

    len -= n;
    src += n;
    dstva = va0 + PGSIZE;
  }
  return 0;
}

// Copy from user to kernel.
// Copy len bytes to dst from virtual address srcva in a given page table.
// Return 0 on success, -1 on error.
int
copyin(pagetable_t pagetable, char *dst, uint64 srcva, uint64 len)
{
  uint64 n, va0, pa0;

  while(len > 0){
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0)
      return -1;
    n = PGSIZE - (srcva - va0);
    if(n > len)
      n = len;
    memmove(dst, (void *)(pa0 + (srcva - va0)), n);

    len -= n;
    dst += n;
    srcva = va0 + PGSIZE;
  }
  return 0;
}

// Copy a null-terminated string from user to kernel.
// Copy bytes to dst from virtual address srcva in a given page table,
// until a '\0', or max.
// Return 0 on success, -1 on error.
int
copyinstr(pagetable_t pagetable, char *dst, uint64 srcva, uint64 max)
{
  uint64 n, va0, pa0;
  int got_null = 0;

  while(got_null == 0 && max > 0){
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0)
      return -1;
    n = PGSIZE - (srcva - va0);
    if(n > max)
      n = max;

    char *p = (char *) (pa0 + (srcva - va0));
    while(n > 0){
      if(*p == '\0'){
        *dst = '\0';
        got_null = 1;
        break;
      } else {
        *dst = *p;
      }
      --n;
      --max;
      p++;
      dst++;
    }

    srcva = va0 + PGSIZE;
  }
  if(got_null){
    return 0;
  } else {
    return -1;
  }
}

// =============================================================================
// update-by-Ye: mmap 实验 —— 虚拟内存区域（VMA）与懒分配缺页处理
//
// 本文件新增函数配合 sys_mmap/sys_munmap 使用，实现"按需映射"：
//   - mmap 时只记录 VMA，不分配物理页、不读文件；
//   - 用户首次访问映射地址时触发缺页异常，由 vmfault 分配页并读文件；
//   - munmap/exit 时写回 MAP_SHARED 脏页并释放资源。
// =============================================================================

// 取消用户页表中的一段连续映射，但容忍"尚未 fault 的页"。
//
// 与 uvmunmap 的区别：
//   - uvmunmap：要求每一页都已映射，否则 panic；
//   - uvmunmap_lazy：跳过 PTE 不存在或未置 PTE_V 的页，只处理已 fault 的页。
//
// 为什么需要 lazy 版本？
//   mmap 采用懒分配，映射 3 页可能只访问了 1 页，munmap 时另外 2 页
//   在页表中根本没有条目，若用 uvmunmap 会直接 panic。
//
// 参数：
//   pagetable — 目标进程的用户页表
//   va        — 起始虚拟地址（须页对齐）
//   npages    — 要取消映射的页数
//   do_free   — 非 0 时释放对应物理页（kfree），否则只清 PTE
void
uvmunmap_lazy(pagetable_t pagetable, uint64 va, uint64 npages, int do_free)
{
  uint64 a;
  pte_t *pte;

  for(a = va; a < va + npages*PGSIZE; a += PGSIZE){
    // walk(..., alloc=0)：只查找 PTE，不创建中间页表页
    if((pte = walk(pagetable, a, 0)) == 0)
      continue;   // 页表路径不存在，说明该页从未 fault，跳过
    if((*pte & PTE_V) == 0)
      continue;   // PTE 存在但未有效，同样是未映射页，跳过
    if(do_free){
      uint64 pa = PTE2PA(*pte);
      kfree((void*)pa);   // 释放 fault 时 kalloc 得到的物理页
    }
    *pte = 0;   // 清除页表项，取消虚拟→物理映射
  }
}

// 在进程的 VMA 数组中，查找"包含虚拟地址 va"的那一项。
//
// 判定条件：v->valid && v->addr <= va < v->addr + v->len
// 返回值：找到则返回 VMA 指针，否则返回 0。
//
// 调用场景：
//   - vmfault：缺页时确定 fault 地址属于哪个文件映射
//   - 权限检查：根据 VMA 的 prot 决定是否允许本次访问
struct vma*
vma_find(struct proc *p, uint64 va)
{
  for(int i = 0; i < NVMA; i++){
    struct vma *v = &p->vmas[i];
    if(v->valid && va >= v->addr && va < v->addr + v->len)
      return v;
  }
  return 0;
}

// 为新的 mmap 映射分配一段不重叠的虚拟地址。
//
// 地址空间布局（从低到高）：
//   [0, p->sz)           — 代码、数据、堆（sbrk 管理）
//   [a, a+len)           — mmap 映射区（本函数返回的 a）
//   ...
//   [TRAPFRAME, ...)     — 陷阱帧、跳板（内核固定映射，不可占用）
//
// 算法：
//   1. 从 PGROUNDUP(p->sz) 开始（紧接堆顶）；
//   2. 遍历所有有效 VMA，若某 VMA 的结束地址 end 大于当前 a，
//      则将 a 提升到 PGROUNDUP(end)，避免与已有映射重叠；
//   3. 若 a + len 超过 TRAPFRAME，说明空间不足，返回 0；
//   4. 否则返回 a 作为新映射的起始虚拟地址。
//
// 返回值：成功返回起始地址，失败返回 0（sys_mmap 将其转为 -1）。
uint64
vma_alloc_addr(struct proc *p, uint64 len)
{
  uint64 a = PGROUNDUP(p->sz);

  for(int i = 0; i < NVMA; i++){
    struct vma *v = &p->vmas[i];
    if(v->valid){
      uint64 end = v->addr + v->len;
      if(end > a)
        a = PGROUNDUP(end);   // 跳过已有映射，紧接其后再分配
    }
  }
  if(a + len > TRAPFRAME)
    return 0;   // 超出用户可用上限，mmap 失败
  return a;
}

// 将 MAP_SHARED 映射中已 fault 的物理页写回文件。
//
// MAP_PRIVATE 映射的修改只存在于进程私有内存，不写回磁盘，直接返回。
// MAP_SHARED 映射的修改应对其他进程/后续 open 可见，munmap 前必须写回。
//
// 参数：
//   start — 写回范围起始虚拟地址（页对齐）
//   len   — 写回范围长度（字节）
//
// 对范围内每一页：
//   1. walkaddr 查物理地址；若 pa==0 说明该页从未 fault，无需写回；
//   2. 计算文件偏移：fileoff = v->offset + (a - v->addr)
//      （partial munmap 从头部释放后 v->offset 会更新，保证偏移正确）
//   3. ilock → writei → iunlock，配合 begin_op/end_op 保证日志一致性
//
// 注意：本实现不检查 PTE Dirty 位，凡已映射的 MAP_SHARED 页一律写回。
void
vma_writeback(struct proc *p, struct vma *v, uint64 start, uint64 len)
{
  if((v->flags & MAP_SHARED) == 0)
    return;

  for(uint64 a = start; a < start + len; a += PGSIZE){
    uint64 pa = walkaddr(p->pagetable, a);
    if(pa == 0)
      continue;   // 懒分配：该页尚未 fault，内存中无数据，跳过

    uint64 fileoff = v->offset + (a - v->addr);
    begin_op();
    ilock(v->f->ip);
    // writei 第二个参数 0 表示 src 是内核地址；pa 来自 kalloc，内核可直接访问
    writei(v->f->ip, 0, pa, fileoff, PGSIZE);
    iunlock(v->f->ip);
    end_op();
  }
}

// 释放当前进程的全部 VMA（exit / exec 替换地址空间时调用）。
//
// 对每个有效 VMA 依次执行：
//   1. vma_writeback  — MAP_SHARED 脏页写回文件
//   2. uvmunmap_lazy  — 取消页表映射并 kfree 物理页
//   3. fileclose      — 递减 struct file 引用计数（mmap 时 filedup 过）
//   4. 清零 valid/f   — 标记 VMA 槽位空闲
//
// 为什么 exit/exec 必须调用？
//   proc_freepagetable 只释放 [0, p->sz) 范围的页；
//   mmap 区域在 p->sz 之上，不清理 VMA 会导致物理页和 file 引用泄漏。
void
vmafree_all(struct proc *p)
{
  for(int i = 0; i < NVMA; i++){
    struct vma *v = &p->vmas[i];
    if(v->valid){
      vma_writeback(p, v, v->addr, v->len);
      uvmunmap_lazy(p->pagetable, v->addr, v->len/PGSIZE, 1);
      fileclose(v->f);
      v->valid = 0;
      v->f = 0;
    }
  }
}

// mmap 懒分配的核心：处理用户态缺页异常，按需建立页表映射。
//
// 由 usertrap 在 scause 为 12/13/15 时调用：
//   scause 12 — 取指缺页（store/fetch instruction）
//   scause 13 — 读缺页（load page fault）
//   scause 15 — 写缺页（store/AMO page fault）
//
// 参数：
//   pagetable — 当前进程用户页表
//   va        — fault 虚拟地址（来自 r_stval()）
//   cause     — 异常原因码（r_scause()）
//
// 返回值：0 成功，-1 失败（usertrap 会 kill 进程）
//
// 处理流程：
//   1. vma_find     — 确认 va 落在某个 VMA 内，否则非法访问
//   2. 权限检查     — 写 fault 需 PROT_WRITE，读 fault 需 PROT_READ 等
//   3. 已映射检查   — 若该页已有映射（并发/重复 fault），直接返回 0
//   4. kalloc       — 分配一页物理内存并清零
//   5. readi        — 从 VMA 绑定文件的 fileoff 处读入最多 PGSIZE 字节
//                     文件不足 PGSIZE 的部分保持 0（memset 保证）
//   6. mappages     — 按 VMA 的 prot 设置 PTE_R/W/X/U 并建立映射
int
vmfault(pagetable_t pagetable, uint64 va, int cause)
{
  struct proc *p = myproc();
  struct vma *v = vma_find(p, va);
  char *mem;
  uint64 pg;
  int perm;
  uint64 fileoff;
  int n;

  if(v == 0)
    return -1;   // va 不在任何 VMA 范围内，无法处理

  // 按缺页类型检查 VMA 权限，防止只读映射被写入
  if(cause == 15 && (v->prot & PROT_WRITE) == 0)
    return -1;
  if(cause == 13 && (v->prot & PROT_READ) == 0)
    return -1;
  if(cause == 12 && (v->prot & PROT_EXEC) == 0)
    return -1;

  pg = PGROUNDDOWN(va);
  if(walkaddr(pagetable, pg) != 0)
    return 0;   // 页已映射（例如另一 hart 刚 fault 完），无需重复处理

  mem = kalloc();
  if(mem == 0)
    return -1;   // 物理内存耗尽
  memset(mem, 0, PGSIZE);   // 清零：文件短于 PGSIZE 的尾部字节为 0

  // 计算文件内偏移：VMA 起始偏移 + 页在映射区内的偏移
  fileoff = v->offset + (pg - v->addr);
  ilock(v->f->ip);
  // readi 第二个参数 0 表示 dst 是内核地址；读入 fault 页对应的文件块
  n = readi(v->f->ip, 0, (uint64)mem, fileoff, PGSIZE);
  iunlock(v->f->ip);
  if(n < 0){
    kfree(mem);
    return -1;
  }

  // 根据 mmap 的 prot 参数设置 RISC-V 页表权限位
  perm = PTE_U;   // 用户态可访问
  if(v->prot & PROT_READ)
    perm |= PTE_R;
  if(v->prot & PROT_WRITE)
    perm |= PTE_W;
  if(v->prot & PROT_EXEC)
    perm |= PTE_X;

  if(mappages(pagetable, pg, PGSIZE, (uint64)mem, perm) != 0){
    kfree(mem);   // 页表页分配失败等情况，回收物理页
    return -1;
  }
  return 0;
}
