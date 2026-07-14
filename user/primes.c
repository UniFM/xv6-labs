#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

// 筛阶段：从左邻管道读数，第一个数 p 必为素数；
// 不能被 p 整除的数经右邻管道交给下一阶段进程。
void
sieve(int left[])
{
  int p, n;
  int right[2];

  // 本进程只从左邻读，关掉本端写端，避免资源泄漏
  close(left[1]);

  // 左邻写端全关且无数据时 read 返回 0，说明流水线结束
  if(read(left[0], &p, sizeof(p)) == 0){
    close(left[0]);
    exit(0);
  }
  // 阶段中读到的第一个数一定是素数
  printf("prime %d\n", p);

  // 需要时才建右邻进程，形成下一个筛阶段
  pipe(right);
  if(fork() == 0){
    close(left[0]);   // 子进程不再读左邻
    sieve(right);     // 递归：right 成为下一阶段的 left
  } else {
    close(right[0]);  // 父进程只向右邻写
    while(read(left[0], &n, sizeof(n)) != 0){
      // 埃筛：去掉 p 的倍数，其余交给右邻
      if(n % p != 0)
        write(right[1], &n, sizeof(n));
    }
    close(left[0]);
    close(right[1]);  // 关写端 → 右邻 read 得 0，整条链才能退出
    wait(0);          // 等待右邻（及其后代）全部结束
    exit(0);
  }
}

int
main(int argc, char *argv[])
{
  int p[2];
  int i;

  // 主进程把 2..35 喂进管道线；xv6 进程/fd 有限，故停在 35
  pipe(p);
  if(fork() == 0){
    sieve(p);
  } else {
    close(p[0]);      // 主进程只写不读
    for(i = 2; i <= 35; i++)
      write(p[1], &i, sizeof(i));  // 直接传 4 字节 int，不用 ASCII
    close(p[1]);      // 喂完关写端，触发筛链结束
    wait(0);          // 等整条管道线（所有筛进程）退出
    exit(0);
  }
}
