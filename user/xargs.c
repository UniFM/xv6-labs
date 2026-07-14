#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/param.h"
#include "user/user.h"

// xargs：从 stdin 按行读；每一行作为一个附加参数，
// 追加到 xargs 后面的命令参数末尾，再 fork+exec 执行（类似 xargs -n 1）。
int
main(int argc, char *argv[])
{
  char buf[512];
  char *nargv[MAXARG];
  int i, n, idx;
  char c;

  if(argc < 2){
    fprintf(2, "usage: xargs command ...\n");
    exit(1);
  }

  // 拷贝固定参数：xargs echo bye → nargv[0]="echo", nargv[1]="bye"
  for(i = 1; i < argc; i++)
    nargv[i - 1] = argv[i];

  idx = 0;
  while((n = read(0, &c, 1)) > 0){
    if(c == '\n'){
      // 一行结束：整行（含空格）作为一个参数，不按空白切词
      buf[idx] = 0;
      nargv[argc - 1] = buf;   // 接在固定参数后面
      nargv[argc] = 0;         // exec 要求 argv 以 NULL 结尾

      if(fork() == 0){
        exec(nargv[0], nargv);
        fprintf(2, "xargs: exec %s failed\n", nargv[0]);
        exit(1);
      }
      wait(0);                 // 等本行命令跑完再处理下一行
      idx = 0;
    } else {
      if(idx < sizeof(buf) - 1)
        buf[idx++] = c;
    }
  }

  // 末行可能没有 '\n'，缓冲区里还有内容时补跑一次
  if(idx > 0){
    buf[idx] = 0;
    nargv[argc - 1] = buf;
    nargv[argc] = 0;
    if(fork() == 0){
      exec(nargv[0], nargv);
      fprintf(2, "xargs: exec %s failed\n", nargv[0]);
      exit(1);
    }
    wait(0);
  }
  exit(0);
}
