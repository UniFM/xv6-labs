#include "types.h"
#include "riscv.h"
#include "param.h"
#include "defs.h"
#include "date.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"

uint64
sys_exit(void)
{
  int n;
  if(argint(0, &n) < 0)
    return -1;
  exit(n);
  return 0;  // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return fork();
}

uint64
sys_wait(void)
{
  uint64 p;
  if(argaddr(0, &p) < 0)
    return -1;
  return wait(p);
}

uint64
sys_sbrk(void)
{
  int addr;
  int n;

  if(argint(0, &n) < 0)
    return -1;
  
  addr = myproc()->sz;
  if(growproc(n) < 0)
    return -1;
  return addr;
}

uint64
sys_sleep(void)
{
  int n;
  uint ticks0;


  if(argint(0, &n) < 0)
    return -1;
  acquire(&tickslock);
  ticks0 = ticks;
  while(ticks - ticks0 < n){
    if(myproc()->killed){
      release(&tickslock);
      return -1;
    }
    sleep(&ticks, &tickslock);
  }
  release(&tickslock);
  return 0;
}


#ifdef LAB_PGTBL
// Update-by-Ye ：报告哪些页自上次以来被访问过（依赖 PTE_A）
// 用户态 pgaccess(va, npages, user_mask) 进入内核后的入口：
// 取参数 → 校验 → 调页表扫描 → 把位图拷回用户空间

// 用户 pgaccess(buf, 32, &abits)
//   → usys.S ecall
//   → syscall() 查表
//   → sys_pgaccess()     ← 本函数
//   → vmcheckaccess()
//   → copyout → 用户 abits
uint64 sys_pgaccess(void)
{
  uint64 va, uaddr;    // 用户传入的起始虚拟地址, 用户空间里存放结果位图的地址
  int npages;
  uint64 mask = 0;    // 内核里扫描出的访问位图
  struct proc *p = myproc();
  // 取参数 → 校验 → 调页表扫描 → 把位图拷回用户空间
  if(argaddr(0, &va) < 0 || argint(1, &npages) < 0 || argaddr(2, &uaddr) < 0)
    return -1;
  if(npages <= 0 || npages > 64)
    return -1;
  // 用当前进程的页表，从 va 起查 npages 页：
  // 有 PTE_A 的把对应 bit 写入 mask，并清掉 PTE_A，表示该页被访问过
  if(vmcheckaccess(p->pagetable, va, npages, &mask) < 0)
    return -1;

  // 用户缓冲通常是 unsigned int（测试用），只拷贝 4 字节避免越界写
  // copyout(页表, 用户目标地址, 内核源, 长度)：按用户页表把内核缓冲区拷到用户 VA
  if(copyout(p->pagetable, uaddr, (char *)&mask,
             npages <= 32 ? sizeof(uint) : sizeof(mask)) < 0)
    return -1;
  return 0;
}
#endif

uint64
sys_kill(void)
{
  int pid;

  if(argint(0, &pid) < 0)
    return -1;
  return kill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}
