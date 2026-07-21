// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

// update-by-Ye: 每个 CPU 独立空闲链表，降低全局 kmem 锁竞争
struct {
  struct spinlock lock;
  struct run *freelist;
} kmem[NCPU];

static char kmem_lock_names[NCPU][16];

// update-by-Ye: 初始化每核分配器，并把 [end, PHYSTOP) 全部挂入当前 CPU 的空闲链表
void
kinit()
{
  for(int i = 0; i < NCPU; i++){
    // 为每把锁生成唯一名字，写入 kmem_lock_names[i]
    // int snprintf(char *buf, int sz, char *fmt, ...);
    snprintf(kmem_lock_names[i], sizeof(kmem_lock_names[i]), "kmem%d", i);
    initlock(&kmem[i].lock, kmem_lock_names[i]);
    kmem[i].freelist = 0;
  }
  freerange(end, (void*)PHYSTOP);
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE)
    kfree(p);
}

// update-by-Ye: 从其他 CPU 窃取约一半空闲页，追加到 CPU id 的链表上
// 1. 遍历其他 CPU（ci = 0..NCPU-1，跳过 ci == id）
// 2. 尝试从 kmem[ci] 偷约一半的页
// 3. 若 ci 的链表也是空的，试下一个 CPU
// 4. 偷成功后，挂到 kmem[id] 的链表上，return
//    若所有 CPU 都没有页，循环结束（函数自然返回，kalloc 仍可能失败）
static void
steal(int id)
{
  for(int ci = 0; ci < NCPU; ci++){
    struct run *r;
    struct run *slow;
    struct run *fast;
    struct run *stolen;
    struct run *tail;

    if(ci == id)
      continue;
    acquire(&kmem[ci].lock);
    r = kmem[ci].freelist;
    if(r == 0){
      release(&kmem[ci].lock);
      continue;
    }
    // 快慢指针找中间，把前半段偷走
    slow = r;
    fast = r;
    while(fast && fast->next){
      slow = slow->next;     // 慢指针：每次走 1 步
      fast = fast->next->next;     // 快指针：每次走 2 步
    }
    stolen = r;   // 被偷走的链表头 = 原链表头
    if(slow != r){
      // 情况 A：至少 2 个节点，在中间 slow 处切开
      kmem[ci].freelist = slow->next;  // ci 保留后半段
      slow->next = 0;                  // 截断，stolen 是独立链表
    } else {
      // 情况 B：只有 1 个节点，全偷走
      kmem[ci].freelist = r->next;     // ci 变空
      r->next = 0;
    }
    release(&kmem[ci].lock);

    acquire(&kmem[id].lock);
    tail = stolen;
    while(tail->next)
      tail = tail->next;              // 找到 stolen 链表的尾
    tail->next = kmem[id].freelist;   // 尾巴接上 id 原有链表
    kmem[id].freelist = stolen;       // id 的新头 = 偷来的头
    release(&kmem[id].lock);
    return;
  }
}

// Free the page of physical memory pointed at by v,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void *pa)
{
  struct run *r;

  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run*)pa;

  push_off();
  int id = cpuid();
  pop_off();

  acquire(&kmem[id].lock);
  r->next = kmem[id].freelist;
  kmem[id].freelist = r;
  release(&kmem[id].lock);
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *
kalloc(void)
{
  struct run *r;

  push_off();
  int id = cpuid();
  pop_off();

  acquire(&kmem[id].lock);
  r = kmem[id].freelist;
  if(r)
    kmem[id].freelist = r->next;
  release(&kmem[id].lock);

  if(r == 0){
    steal(id);
    acquire(&kmem[id].lock);
    r = kmem[id].freelist;
    if(r)
      kmem[id].freelist = r->next;
    release(&kmem[id].lock);
  }

  if(r)
    memset((char*)r, 5, PGSIZE); // fill with junk
  return (void*)r;
}
