// Buffer cache.
//
// Use a hash table with one spinlock per bucket.
// Cache misses are serialized, and unused buffers are
// recycled according to their last-use timestamp.

#include "types.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
#include "buf.h"

#define NBUCKET 31

extern uint ticks;

struct {
  // Only cache misses / eviction use this lock.
  struct spinlock eviction_lock;

  struct spinlock bucket_lock[NBUCKET];
  struct buf head[NBUCKET];

  struct buf buf[NBUF];
} bcache;

static int
bhash(uint blockno)
{
  return blockno % NBUCKET;
}

static void
bremove(struct buf *b)
{
  b->prev->next = b->next;
  b->next->prev = b->prev;
}

static void
binsert(int h, struct buf *b)
{
  b->next = bcache.head[h].next;
  b->prev = &bcache.head[h];
  bcache.head[h].next->prev = b;
  bcache.head[h].next = b;
}

static uint
btime(void)
{
  uint t;

  acquire(&tickslock);
  t = ticks;
  release(&tickslock);

  return t;
}

void
binit(void)
{
  struct buf *b;

  initlock(&bcache.eviction_lock, "bcache.eviction");

  for(int i = 0; i < NBUCKET; i++){
    initlock(&bcache.bucket_lock[i], "bcache.bucket");

    bcache.head[i].prev = &bcache.head[i];
    bcache.head[i].next = &bcache.head[i];
  }

  // Spread initially-unused buffers among all buckets.
  for(b = bcache.buf; b < bcache.buf + NBUF; b++){
    initsleeplock(&b->lock, "buffer");

    b->valid = 0;
    b->refcnt = 0;
    b->timestamp = 0;

    b->dev = (uint)-1;
    b->blockno = (uint)-1;

    int h = (b - bcache.buf) % NBUCKET;
    binsert(h, b);
  }
}

// Look through buffer cache for block on device dev.
// If not found, recycle the least-recently-used unused buffer.
// Return with the buffer's sleeplock held.
static struct buf*
bget(uint dev, uint blockno)
{
  struct buf *b;
  struct buf *victim;
  int h = bhash(blockno);

  // Fast path: search only this block's hash bucket.
  acquire(&bcache.bucket_lock[h]);

  for(b = bcache.head[h].next;
      b != &bcache.head[h];
      b = b->next){
    if(b->dev == dev && b->blockno == blockno){
      b->refcnt++;

      release(&bcache.bucket_lock[h]);

      acquiresleep(&b->lock);
      return b;
    }
  }

  release(&bcache.bucket_lock[h]);

  /*
   * Cache miss.
   *
   * Serialize allocation so two CPUs cannot create two cached
   * copies of the same disk block.
   */
  acquire(&bcache.eviction_lock);

  // Re-check after acquiring eviction_lock.
  acquire(&bcache.bucket_lock[h]);

  for(b = bcache.head[h].next;
      b != &bcache.head[h];
      b = b->next){
    if(b->dev == dev && b->blockno == blockno){
      b->refcnt++;

      release(&bcache.bucket_lock[h]);
      release(&bcache.eviction_lock);

      acquiresleep(&b->lock);
      return b;
    }
  }

  release(&bcache.bucket_lock[h]);

  /*
   * Find the least-recently-used buffer whose refcnt is zero.
   *
   * We examine one bucket at a time, instead of holding every
   * bucket lock simultaneously. This keeps contention low.
   */
  for(;;){
    victim = 0;
    uint oldest = (uint)-1;
    int victim_bucket = -1;

    for(int i = 0; i < NBUCKET; i++){
      acquire(&bcache.bucket_lock[i]);

      for(b = bcache.head[i].next;
          b != &bcache.head[i];
          b = b->next){
        if(b->refcnt == 0 &&
           (victim == 0 || b->timestamp < oldest)){
          victim = b;
          oldest = b->timestamp;
          victim_bucket = i;
        }
      }

      release(&bcache.bucket_lock[i]);
    }

    if(victim == 0){
      release(&bcache.eviction_lock);
      panic("bget: no buffers");
    }

    /*
     * Between the scan and this point another CPU might have
     * started using victim. Re-lock its bucket and verify it.
     */
    acquire(&bcache.bucket_lock[victim_bucket]);

    if(victim->refcnt != 0 ||
       victim->timestamp != oldest){
      release(&bcache.bucket_lock[victim_bucket]);
      continue;
    }

    /*
     * Reserve it while holding its bucket lock. Once refcnt is
     * one, nobody else can select it for eviction.
     */
    victim->refcnt = 1;
    bremove(victim);

    release(&bcache.bucket_lock[victim_bucket]);

    break;
  }

  /*
   * victim is now reserved and not visible in any hash bucket.
   * eviction_lock prevents another cache miss from creating the
   * requested block while we prepare this buffer.
   */
  acquiresleep(&victim->lock);

  victim->dev = dev;
  victim->blockno = blockno;
  victim->valid = 0;

  // Publish the new identity.
  acquire(&bcache.bucket_lock[h]);
  binsert(h, victim);
  release(&bcache.bucket_lock[h]);

  release(&bcache.eviction_lock);

  return victim;
}

// Return a locked buf with the contents of the indicated block.
struct buf*
bread(uint dev, uint blockno)
{
  struct buf *b;

  b = bget(dev, blockno);

  if(!b->valid){
    virtio_disk_rw(b, 0);
    b->valid = 1;
  }

  return b;
}

// Write b's contents to disk. Must be locked.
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
  uint now;

  if(!holdingsleep(&b->lock))
    panic("brelse");

  releasesleep(&b->lock);

  /*
   * Read the clock before taking the bucket lock.
   * The timestamp matters when the last reference disappears.
   */
  now = btime();

  int h = bhash(b->blockno);

  acquire(&bcache.bucket_lock[h]);

  b->refcnt--;

  if(b->refcnt == 0)
    b->timestamp = now;

  release(&bcache.bucket_lock[h]);
}

void
bpin(struct buf *b)
{
  int h = bhash(b->blockno);

  acquire(&bcache.bucket_lock[h]);
  b->refcnt++;
  release(&bcache.bucket_lock[h]);
}

void
bunpin(struct buf *b)
{
  uint now = btime();
  int h = bhash(b->blockno);

  acquire(&bcache.bucket_lock[h]);

  b->refcnt--;

  if(b->refcnt == 0)
    b->timestamp = now;

  release(&bcache.bucket_lock[h]);
}
