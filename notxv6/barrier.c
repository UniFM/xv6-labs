#include <stdlib.h>
#include <unistd.h>
#include <stdio.h>
#include <assert.h>
#include <pthread.h>

static int nthread = 1;
static int round = 0;

struct barrier {
  pthread_mutex_t barrier_mutex;
  pthread_cond_t barrier_cond;
  int nthread;      // Number of threads that have reached this round of the barrier
  int round;     // Barrier round
} bstate;

static void
barrier_init(void)
{
  assert(pthread_mutex_init(&bstate.barrier_mutex, NULL) == 0);
  assert(pthread_cond_init(&bstate.barrier_cond, NULL) == 0);
  bstate.nthread = 0;
}

// update-by-Ye: barrier — 线程屏障：所有 nthread 个线程到齐后才一起进入下一轮
static void 
barrier()
{
  pthread_mutex_lock(&bstate.barrier_mutex);

  // 记录到达当前轮次的线程数
  bstate.nthread++;
  if(bstate.nthread == nthread) {
    // 最后一个到达的线程：清零计数、进入下一轮、唤醒所有等待者
    bstate.nthread = 0;
    bstate.round++;
    // 唤醒所有在条件变量 bstate.barrier_cond 上休眠的线程
    pthread_cond_broadcast(&bstate.barrier_cond);
  } else {
    // 未到齐则等待；用局部 round 避免快线程进入下一轮时与上一轮混淆
    int r = bstate.round;
    while(r == bstate.round)
      // 在条件变量 bstate.barrier_cond 上休眠，
      // 并释放互斥锁 bstate.barrier_mutex；被唤醒时重新获取该锁
      pthread_cond_wait(&bstate.barrier_cond, &bstate.barrier_mutex);
  }

  pthread_mutex_unlock(&bstate.barrier_mutex);
}

static void *
thread(void *xa)
{
  long n = (long) xa;
  long delay;
  int i;

  for (i = 0; i < 20000; i++) {
    int t = bstate.round;
    assert (i == t);
    barrier();
    usleep(random() % 100);
  }

  return 0;
}

int
main(int argc, char *argv[])
{
  pthread_t *tha;
  void *value;
  long i;
  double t1, t0;

  if (argc < 2) {
    fprintf(stderr, "%s: %s nthread\n", argv[0], argv[0]);
    exit(-1);
  }
  nthread = atoi(argv[1]);
  tha = malloc(sizeof(pthread_t) * nthread);
  srandom(0);

  barrier_init();

  for(i = 0; i < nthread; i++) {
    assert(pthread_create(&tha[i], NULL, thread, (void *) i) == 0);
  }
  for(i = 0; i < nthread; i++) {
    assert(pthread_join(tha[i], &value) == 0);
  }
  printf("OK; passed\n");
}
