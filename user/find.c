#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/fs.h"

// 在 path 所指子树中查找名为 name 的普通文件并打印完整路径
void find(char *path, char *name)
{
  char buf[512], *p;
  int fd;
  struct dirent de;
  struct stat st;

  if((fd = open(path, 0)) < 0){
    fprintf(2, "find: cannot open %s\n", path);
    return;
  }
  if(fstat(fd, &st) < 0){
    fprintf(2, "find: cannot stat %s\n", path);
    close(fd);
    return;
  }

  // 当前路径是普通文件：比对其“最后一段”文件名
  if(st.type == T_FILE){
    for(p = path + strlen(path); p >= path && *p != '/'; p--)
      ;
    p++;
    if(strcmp(p, name) == 0)
      printf("%s\n", path);
  } else if(st.type == T_DIR){
    // 拼接 path/子名 时预留 DIRSIZ + '/' + '\0'
    if(strlen(path) + 1 + DIRSIZ + 1 > sizeof(buf)){
      fprintf(2, "find: path too long\n");
      close(fd);
      return;
    }
    strcpy(buf, path);
    p = buf + strlen(buf);
    *p++ = '/';
    // 目录内容是一串 struct dirent（与 ls.c 相同）
    while(read(fd, &de, sizeof(de)) == sizeof(de)){
      if(de.inum == 0)                    // 空目录项
        continue;
      if(strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0)
        continue;                         // 避免死循环
      memmove(p, de.name, DIRSIZ);
      p[DIRSIZ] = 0;                      // 保证路径字符串以 \0 结尾
      find(buf, name);                    // 递归：入口再 open/fstat 判类型
    }
  }
  close(fd);
}

int main(int argc, char *argv[])
{
  if(argc != 3){
    fprintf(2, "usage: find <path> <name>\n");
    exit(1);
  }
  find(argv[1], argv[2]);
  exit(0);
}
