#include "types.h"
#include "riscv.h"
#include "param.h"
#include "defs.h"
#include "date.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"

uint64
sys_exit(void)
{
  int n;
  if(argint(0, &n) < 0)
    return -1;
  exit(n);
  return 0;  // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return fork();
}

uint64
sys_wait(void)
{
  uint64 p;
  if(argaddr(0, &p) < 0)
    return -1;
  return wait(p);
}

uint64
sys_sbrk(void)
{
  int addr;
  int n;

  if(argint(0, &n) < 0)
    return -1;
  
  addr = myproc()->sz;
  if(growproc(n) < 0)
    return -1;
  return addr;
}

uint64
sys_sleep(void)
{
  int n;
  uint ticks0;


  if(argint(0, &n) < 0)
    return -1;
  acquire(&tickslock);
  ticks0 = ticks;
  while(ticks - ticks0 < n){
    if(myproc()->killed){
      release(&tickslock);
      return -1;
    }
    sleep(&ticks, &tickslock);
  }
  release(&tickslock);
  return 0;
}


#ifdef LAB_PGTBL
uint64
sys_pgaccess(void)
{
  uint64 start;
  int npages;
  uint64 user_mask;
  uint mask = 0;
  struct proc *p = myproc();

  argaddr(0, &start);
  argint(1, &npages);
  argaddr(2, &user_mask);

  // We use a 32-bit bitmask.
  if(npages < 0 || npages > 32)
    return -1;

  for(int i = 0; i < npages; i++){
    pte_t *pte = walk(p->pagetable, start + (uint64)i * PGSIZE, 0);

    if(pte == 0 || (*pte & PTE_V) == 0)
      return -1;

    if(*pte & PTE_A){
      mask |= (1U << i);

      // Clear the accessed bit so that the next pgaccess()
      // reports only accesses since this call.
      *pte &= ~PTE_A;
    }
  }

  if(copyout(p->pagetable,
             user_mask,
             (char *)&mask,
             sizeof(mask)) < 0)
    return -1;

  return 0;
}
#endif

uint64
sys_kill(void)
{
  int pid;

  if(argint(0, &pid) < 0)
    return -1;
  return kill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}
