// Buffer cache.
//
// The buffer cache is a linked list of buf structures holding
// cached copies of disk block contents.  Caching disk blocks
// in memory reduces the number of disk reads and also provides
// a synchronization point for disk blocks used by multiple processes.
//
// Interface:
// * To get a buffer for a particular disk block, call bread.
// * After changing buffer data, call bwrite to write it to disk.
// * When done with the buffer, call brelse.
// * Do not use the buffer after calling brelse.
// * Only one process at a time can use a buffer,
//     so do not keep them longer than necessary.


#include "types.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
#include "buf.h"

// update-by-Ye: 哈希桶数量（质数，降低冲突）
#define NBUCKET 97

struct bucket {
  struct spinlock lock;
  struct buf *head;
};

struct {
  struct bucket buckets[NBUCKET];
  struct spinlock evict_lock;
  struct buf buf[NBUF];
} bcache;

static char bucket_lock_names[NBUCKET][16];

// update-by-Ye: 把磁盘块映射到桶号 0..96
static uint
hash(uint dev, uint blockno)
{
  return (dev ^ blockno) % NBUCKET;
}

// struct buf {
//   int valid;   // has data been read from disk?
//   int disk;    // does disk "own" buf?
//   uint dev;       // 哪个磁盘设备
//   uint blockno;   // 该磁盘上的第几个块
//   struct sleeplock lock;
//   uint refcnt;    // 引用计数，表示有多少进程正在使用该缓存块
//   struct buf *prev; // unused (was LRU cache list)
//   struct buf *next; // hash bucket chain
//   uint timestamp;   // update-by-Ye: LRU 时间戳，替代全局 LRU 链表
//   uchar data[BSIZE];  // 这块磁盘内容在内存里的副本
// };

// update-by-Ye: 从链表中unlink指定 buf
static void
bucket_remove(int key, struct buf *b)
{
  struct buf **pp = &bcache.buckets[key].head;
  for(; *pp; pp = &(*pp)->next){
    if(*pp == b){
      *pp = b->next;
      return;
    }
  }
}

// update-by-Ye: 桶内单向链表的头插
static void
bucket_insert(int key, struct buf *b)
{
  b->next = bcache.buckets[key].head;
  bcache.buckets[key].head = b;
}

// update-by-Ye: 按桶号从小到大加锁，避免死锁
static void
acquire_buckets(int k1, int k2)
{
  if(k1 == k2){
    acquire(&bcache.buckets[k1].lock);
  } else if(k1 < k2){
    acquire(&bcache.buckets[k1].lock);
    acquire(&bcache.buckets[k2].lock);
  } else {
    acquire(&bcache.buckets[k2].lock);
    acquire(&bcache.buckets[k1].lock);
  }
}

// update-by-Ye: 按桶号从小到大解锁，避免死锁
static void
release_buckets(int k1, int k2)
{
  if(k1 == k2){
    release(&bcache.buckets[k1].lock);
  } else {
    release(&bcache.buckets[k1].lock);
    release(&bcache.buckets[k2].lock);
  }
}

// update-by-Ye: 初始化缓存系统
void
binit(void)
{
  struct buf *b;

  initlock(&bcache.evict_lock, "bcache_evict");
  for(int i = 0; i < NBUCKET; i++){
    snprintf(bucket_lock_names[i], sizeof(bucket_lock_names[i]),
             "bcache%d", i);
    initlock(&bcache.buckets[i].lock, bucket_lock_names[i]);
    bcache.buckets[i].head = 0;
  }

  for(b = bcache.buf; b < bcache.buf+NBUF; b++){
    initsleeplock(&b->lock, "buffer");
    b->next = 0;
    b->refcnt = 0;
    b->timestamp = 0;
  }
}

// Look through buffer cache for block on device dev.
// If not found, allocate a buffer.
// In either case, return locked buffer.
// 返回持有该磁盘块的 buffer，且已 acquiresleep(&b->lock)
static struct buf*
bget(uint dev, uint blockno)
{
  struct buf *b;
  uint key = hash(dev, blockno);

  acquire(&bcache.buckets[key].lock);
  for(b = bcache.buckets[key].head; b; b = b->next){
    if(b->dev == dev && b->blockno == blockno){
      b->refcnt++;
      b->timestamp = ticks;
      release(&bcache.buckets[key].lock);
      acquiresleep(&b->lock);
      return b;
    }
  }
  release(&bcache.buckets[key].lock);

  // update-by-Ye: 缓存未命中，串行化驱逐过程
  acquire(&bcache.evict_lock);

  for(;;){
    acquire(&bcache.buckets[key].lock);
    for(b = bcache.buckets[key].head; b; b = b->next){
      if(b->dev == dev && b->blockno == blockno){
        b->refcnt++;
        b->timestamp = ticks;
        release(&bcache.buckets[key].lock);
        release(&bcache.evict_lock);
        acquiresleep(&b->lock);
        return b;
      }
    }
    release(&bcache.buckets[key].lock);

    struct buf *victim = 0;
    for(b = bcache.buf; b < bcache.buf+NBUF; b++){
      if(b->refcnt == 0 && (victim == 0 || b->timestamp < victim->timestamp))
        victim = b;
    }
    if(victim == 0)
      panic("bget: no buffers");

    uint old_key = hash(victim->dev, victim->blockno);
    acquire_buckets(old_key, key);

    // 加锁后再次确认 victim 仍空闲，否则重试
    if(victim->refcnt != 0){
      release_buckets(old_key, key);
      continue;
    }

    bucket_remove(old_key, victim);
    victim->dev = dev;
    victim->blockno = blockno;
    victim->valid = 0;
    victim->refcnt = 1;
    victim->timestamp = ticks;
    bucket_insert(key, victim);
    release_buckets(old_key, key);

    release(&bcache.evict_lock);
    acquiresleep(&victim->lock);
    return victim;
  }
}

// Return a locked buf with the contents of the indicated block.
struct buf*
bread(uint dev, uint blockno)
{
  struct buf *b;

  b = bget(dev, blockno);
  if(!b->valid) {
    virtio_disk_rw(b, 0);
    b->valid = 1;
  }
  return b;
}

// Write b's contents to disk.  Must be locked.
void
bwrite(struct buf *b)
{
  if(!holdingsleep(&b->lock))
    panic("bwrite");
  virtio_disk_rw(b, 1);
}

// Release a locked buffer.
void
brelse(struct buf *b)
{
  if(!holdingsleep(&b->lock))
    panic("brelse");

  releasesleep(&b->lock);

  uint key = hash(b->dev, b->blockno);
  acquire(&bcache.buckets[key].lock);
  b->refcnt--;
  if(b->refcnt == 0)
    b->timestamp = ticks;
  release(&bcache.buckets[key].lock);
}

void
bpin(struct buf *b) {
  uint key = hash(b->dev, b->blockno);
  acquire(&bcache.buckets[key].lock);
  b->refcnt++;
  release(&bcache.buckets[key].lock);
}

void
bunpin(struct buf *b) {
  uint key = hash(b->dev, b->blockno);
  acquire(&bcache.buckets[key].lock);
  b->refcnt--;
  release(&bcache.buckets[key].lock);
}
