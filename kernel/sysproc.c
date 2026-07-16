#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "date.h"
#include "param.h"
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

// update-by-Ye: 在 sys_sleep 中插入对 backtrace() 的调用
uint64
sys_sleep(void)
{
  int n;
  uint ticks0;

  if(argint(0, &n) < 0)
    return -1;
  backtrace();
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

// update-by-Ye: sys_sigalarm — 注册/取消周期性用户态报警
// interval 为 tick 间隔，handler 为到期后在用户态执行的函数地址；
// interval==0 且 handler==0 时关闭报警。
uint64
sys_sigalarm(void)
{
  int interval;
  uint64 handler;
  struct proc *p = myproc();
  // 读第 0 个参数 → 从 trapframe->a0 取出 tick 间隔，写入 interval 
  if(argint(0, &interval) < 0)
    // 参数失败就返回 -1 表示系统调用失败
    return -1;
  // 读第 1 个参数 → 从 trapframe->a1 取出 handler 地址，写入 handler
  if(argaddr(1, &handler) < 0)
    return -1;

  p->alarm_interval = interval;
  p->alarm_handler = handler;
  p->alarm_ticks = 0;           // 重新注册时从 0 开始计数
  if(interval == 0)
    p->alarm_handling = 0;      // 关闭报警时允许清除“正在处理”标志
  return 0;
}

// update-by-Ye: sys_sigreturn — handler 结束时恢复被报警中断的用户现场
// 将 alarm_tf 还原到 trapframe，使 usertrapret 回到原中断点继续执行。
uint64
sys_sigreturn(void)
{
  struct proc *p = myproc();

  if(!p->alarm_handling)
    return -1;
  memmove(p->trapframe, &p->alarm_tf, sizeof(struct trapframe));
  p->alarm_handling = 0;        // 允许下一次报警触发
  p->alarm_ticks = 0;             // 重置计数，开始下一周期
  return 0;
}
