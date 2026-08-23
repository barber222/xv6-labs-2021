// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

// Each CPU has its own free list and lock.
struct {
  struct spinlock lock;
  struct run *freelist;
} kmem[NCPU];

#define STEAL_PAGES 64

void
kinit()
{
  for(int i = 0; i < NCPU; i++)
    initlock(&kmem[i].lock, "kmem");

  freerange(end, (void*)PHYSTOP);
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE)
    kfree(p);
}

// Free the page of physical memory pointed at by v,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void *pa)
{
  struct run *r;

  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run*)pa;

  // cpuid() is only safe while interrupts are disabled.
  push_off();
  int id = cpuid();

  acquire(&kmem[id].lock);
  r->next = kmem[id].freelist;
  kmem[id].freelist = r;
  release(&kmem[id].lock);

  pop_off();
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *
kalloc(void)
{
  struct run *r = 0;

  // Keep interrupts disabled while using cpuid(), so that
  // execution cannot move to another CPU.
  push_off();
  int id = cpuid();

  // First try this CPU's own free list.
  acquire(&kmem[id].lock);
  r = kmem[id].freelist;
  if(r)
    kmem[id].freelist = r->next;
  release(&kmem[id].lock);

  // If this CPU has no free pages, steal a batch from another CPU.
  if(r == 0){
    for(int i = 0; i < NCPU; i++){
      if(i == id)
        continue;

      acquire(&kmem[i].lock);

      struct run *head = kmem[i].freelist;

      if(head){
        struct run *tail = head;
        int n = 1;

        // Take at most STEAL_PAGES pages from the other CPU.
        while(n < STEAL_PAGES && tail->next){
          tail = tail->next;
          n++;
        }

        // Detach the pages from the donor CPU.
        kmem[i].freelist = tail->next;
        tail->next = 0;

        release(&kmem[i].lock);

        // Return the first stolen page.
        r = head;
        struct run *rest = head->next;
        r->next = 0;

        // Put the rest into this CPU's free list.
        if(rest){
          acquire(&kmem[id].lock);
          tail->next = kmem[id].freelist;
          kmem[id].freelist = rest;
          release(&kmem[id].lock);
        }

        break;
      }

      release(&kmem[i].lock);
    }
  }

  pop_off();

  if(r)
    memset((char*)r, 5, PGSIZE); // fill with junk

  return (void*)r;
}
