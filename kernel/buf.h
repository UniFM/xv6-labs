struct buf {
  int valid;   // has data been read from disk?
  int disk;    // does disk "own" buf?
  uint dev;       // 哪个磁盘设备
  uint blockno;   // 该磁盘上的第几个块
  struct sleeplock lock;
  uint refcnt;
  struct buf *prev; // unused (was LRU cache list)
  struct buf *next; // hash bucket chain
  uint timestamp;   // update-by-Ye: LRU 时间戳，替代全局 LRU 链表
  uchar data[BSIZE];  // 这块磁盘内容在内存里的副本
};
