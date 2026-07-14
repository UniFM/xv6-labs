#include "kernel/types.h"
#include "user/user.h"
#include "kernel/fs.h"   // DIRSIZ、struct dirent
#include "kernel/stat.h" // T_FILE/T_DIR、struct stat

// struct dirent {
//   ushort inum;       // inode 号；0 表示空槽
//   char name[DIRSIZ]; // 文件名，最多 14 字节，不一定有 '\0'
// };
// struct stat 里常用字段：
// type（类型）、ino（inode）、size（字节数）

char* fmtname(char *path)    // 把路径变成对齐后的短名字
{
  static char buf[DIRSIZ+1];
  char *p;

  // Find first character after last slash.
  // 从最后一个 / 开始往前找，找到第一个不是 / 的字符
  for(p=path+strlen(path); p >= path && *p != '/'; p--)
    ;
  p++;

  // Return blank-padded name.
  // 如果名字长度超过 DIRSIZ，直接返回原名字
  if(strlen(p) >= DIRSIZ)
    return p;
  // 否则，把名字复制到 buf 中，并填充空格
  memmove(buf, p, strlen(p));
  memset(buf+strlen(p), ' ', DIRSIZ-strlen(p));
  return buf;
}

void ls(char *path)    // 列出 path 目录下的所有文件
{
  char buf[512], *p;
  int fd;
  struct dirent de;
  struct stat st;

  if((fd = open(path, 0)) < 0){  // open(path, 0)：只读打开（0 即 O_RDONLY）
    fprintf(2, "ls: cannot open %s\n", path);
    return;
  }

  if(fstat(fd, &st) < 0){  // fstat：按已打开的 fd 填 stat，看它是文件还是目录
    fprintf(2, "ls: cannot stat %s\n", path);
    close(fd);  // 关闭 fd，避免资源泄漏
    return;
  } 

  switch(st.type){  // 根据类型分别处理
  case T_FILE:
    printf("%s %d %d %l\n", fmtname(path), st.type, st.ino, st.size);  // 文件：短名+类型+ino+size
    break;

  case T_DIR:    // 目录：拼路径 + 读 dirent + 再 stat
    if(strlen(path) + 1 + DIRSIZ + 1 > sizeof buf){  // 拼路径时预留 DIRSIZ + '/' + '\0'
      printf("ls: path too long\n");
      break;
    }
    strcpy(buf, path);
    p = buf+strlen(buf);  // 拼路径：buf 末尾加 '/'
    *p++ = '/';
    while(read(fd, &de, sizeof(de)) == sizeof(de)){  // 读 dirent：遍历目录项
      if(de.inum == 0)
        continue;
      memmove(p, de.name, DIRSIZ);
      p[DIRSIZ] = 0;
      if(stat(buf, &st) < 0){
        printf("ls: cannot stat %s\n", buf);
        continue;
      }
      printf("%s %d %d %d\n", fmtname(buf), st.type, st.ino, st.size);
    }
    break;
  }
  close(fd);
}

int main(int argc, char *argv[])
{
  int i;

  if(argc < 2){
    ls(".");
    exit(0);
  }
  for(i=1; i<argc; i++)
    ls(argv[i]);
  exit(0);
}
