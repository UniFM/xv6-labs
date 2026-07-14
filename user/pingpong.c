#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int main(int argc, char *argv[])
{
  int p2c[2], c2p[2];

  pipe(p2c);
  pipe(c2p);
  
  char buf[1];
  
  if(fork() == 0){
    // 子：读父→子，写 pong
    // 关掉不用的端，避免读端永远等写端（泄漏 fd / 死锁风险）
    close(p2c[1]);
    close(c2p[0]);
    read(p2c[0], buf, 1);
    printf("%d: received ping\n", getpid());
    write(c2p[1], buf, 1);
    close(p2c[0]);
    close(c2p[1]);
    exit(0);
  } else {
    // 父：写 ping，读子→父
    close(p2c[0]);
    close(c2p[1]);
    write(p2c[1], "x", 1);
    read(c2p[0], buf, 1);
    printf("%d: received pong\n", getpid());
    close(p2c[1]);
    close(c2p[0]);
    wait(0);   // 回收子进程，避免僵尸
    exit(0);
  }
}
