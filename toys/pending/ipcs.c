/* ipcs.c - provide information on ipc facilities
 *
 * Copyright 2014 Sandeep Sharma <sandeep.jack2756@gmail.com>
 *
 * see http://pubs.opengroup.org/onlinepubs/9699919799/utilities/ipcs.html

USE_IPCS(NEWTOY(ipcs, ">0acptulsqmi:[-cptul]", TOYFLAG_USR|TOYFLAG_BIN))

config IPCS
  bool "ipcs"
  default n
  help
    usage: ipcs [-asmq] [-tcplu] | ipcs {-m|-q|-s} -i ID

    -i Show one resource by ID (requires exactly one of -m, -q, -s)

    Resource specification:
    -a All (default)
    -m Shared memory segments
    -q Message queues
    -s Semaphore arrays

    Output format (last one wins):
    -c Creator
    -l Limits
    -p Process IDs (shared memory and message queues)
    -t Time
    -u Summary
*/

#define FOR_ipcs
#include "toys.h"
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/sem.h>
#include <sys/msg.h>

// glibc only exposes this Linux command with _GNU_SOURCE.
#ifndef IPC_INFO
#define IPC_INFO 3
#endif

GLOBALS(
  char *i;
)

union semun {
  struct semid_ds *buf;
  struct seminfo *__buf;
};

// Print each field before ctime() reuses its static buffer.
static char *ipc_time(time_t t, int brief)
{
  char *s = t ? ctime(&t) : 0;

  return s ? s+(brief ? 4 : 0) : "Not set";
}

static void show_times(time_t first, time_t second, time_t change)
{
  time_t times[] = {first, second, change};
  int i;

  for (i = 0; i<ARRAY_LEN(times); i++) printf(" %-20.16s", ipc_time(times[i], 1));
  xputc('\n');
}

static void show_perm(struct ipc_perm *p)
{
  char *space = FLAG(s) ? "\t " : "\t";

  printf("uid=%u%sgid=%u%scuid=%u%scgid=%u", p->uid, space, p->gid, space,
    p->cuid, space, p->cgid);
  if (FLAG(q)) printf("\tmode=%#o\n", p->mode);
  else printf("\nmode=%#o%saccess_perms=%#o\n", p->mode,
    FLAG(s) ? ", " : "\t", p->mode & 0777);
}

static void show_msg_id(int id)
{
  struct msqid_ds buf;

  if (msgctl(id, IPC_STAT, &buf)<0) perror_exit("msgctl %d", id);

  printf("\nMessage Queue msqid=%d\n", id);
  show_perm(&buf.msg_perm);
  printf("cbytes=%lu\tqbytes=%lu\tqnum=%lu\tlspid=%d\tlrpid=%d\n",
    (unsigned long)buf.msg_cbytes, (unsigned long)buf.msg_qbytes,
    (unsigned long)buf.msg_qnum, buf.msg_lspid, buf.msg_lrpid);
  printf("send_time=%-26.24s\n", ipc_time(buf.msg_stime, 0));
  printf("rcv_time=%-26.24s\n", ipc_time(buf.msg_rtime, 0));
  printf("change_time=%-26.24s\n", ipc_time(buf.msg_ctime, 0));
  xputc('\n');
}

static void show_sem_id(int id)
{
  struct semid_ds buf;
  union semun u = {.buf = &buf};
  int i;

  if (semctl(id, 0, IPC_STAT, u)<0) perror_exit("semctl %d", id);

  printf("\nSemaphore Array semid=%d\n", id);
  show_perm(&buf.sem_perm);
  printf("nsems = %lu\n", (unsigned long)buf.sem_nsems);
  printf("otime = %-26.24s\n", ipc_time(buf.sem_otime, 0));
  printf("ctime = %-26.24s\n", ipc_time(buf.sem_ctime, 0));
  printf("%-10s %-10s %-10s %-10s %-10s\n",
    "semnum", "value", "ncount", "zcount", "pid");

  for (i = 0; i<buf.sem_nsems; i++) {
    int val, nc, zc, pid;

    if ((val = semctl(id, i, GETVAL))<0 || (nc = semctl(id, i, GETNCNT))<0 ||
        (zc = semctl(id, i, GETZCNT))<0 || (pid = semctl(id, i, GETPID))<0)
      perror_exit("semctl %d", id);
    printf("%-10d %-10d %-10d %-10d %-10d\n", i, val, nc, zc, pid);
  }
  xputc('\n');
}

static void show_shm_id(int id)
{
  struct shmid_ds buf;

  if (shmctl(id, IPC_STAT, &buf)<0) perror_exit("shmctl %d", id);

  printf("\nShared memory Segment shmid=%d\n", id);
  show_perm(&buf.shm_perm);
  printf("bytes=%zu\tlpid=%d\tcpid=%d\tnattch=%lu\n",
    buf.shm_segsz, buf.shm_lpid, buf.shm_cpid, (unsigned long)buf.shm_nattch);
  printf("att_time=%-26.24s\n", ipc_time(buf.shm_atime, 0));
  printf("det_time=%-26.24s\n", ipc_time(buf.shm_dtime, 0));
  printf("change_time=%-26.24s\n", ipc_time(buf.shm_ctime, 0));
  xputc('\n');
}

static void show_creators(int id, struct ipc_perm *p)
{
  printf("%-10d %-10o", id, p->mode & 0777);
  printf(" %-10s %-10s", getusername(p->cuid), getgroupname(p->cgid));
  printf(" %-10s %-10s\n", getusername(p->uid), getgroupname(p->gid));
}

static void show_owner(int id, struct ipc_perm *p, int width)
{
  if (!FLAG(t) && !FLAG(p)) printf("0x%08x ", (unsigned)p->__key);
  printf("%-*d %-10.10s", width, id, getusername(p->uid));
}

static void shm_array(void)
{
  struct shm_info shm_buf;
  struct shminfo ipc_buf;
  struct shmid_ds buf;
  int max_nr, i, shmid;

  if (FLAG(l)) {
    if (shmctl(0, IPC_INFO, (struct shmid_ds *)&ipc_buf)<0) {
      perror_msg("shmctl IPC_INFO");
      return;
    }
    printf("------ Shared Memory Limits --------\n");
    printf("max number of segments = %lu\n"
        "max seg size (kbytes) = %lu\n"
        "max total shared memory (pages) = %lu\n"
        "min seg size (bytes) = %lu\n",
        (unsigned long) ipc_buf.shmmni,
        (unsigned long) (ipc_buf.shmmax >> 10),
        (unsigned long) ipc_buf.shmall,
        (unsigned long) ipc_buf.shmmin);
    return;
  }

  if ((max_nr = shmctl(0, SHM_INFO, (struct shmid_ds *)&shm_buf))<0) {
    perror_msg("shmctl SHM_INFO");
    return;
  }

  if (FLAG(u)) {
    printf("------ Shared Memory Status --------\n");
    printf("segments allocated %d\n"
        "pages allocated %lu\n"
        "pages resident  %lu\n"
        "pages swapped   %lu\n"
        "Swap performance: %lu attempts\t%lu successes\n",
        shm_buf.used_ids,
        shm_buf.shm_tot,
        shm_buf.shm_rss,
        shm_buf.shm_swp,
        shm_buf.swap_attempts, shm_buf.swap_successes);
    return;
  }
  if (FLAG(t)) {
    printf("------ Shared Memory Attach/Detach/Change Times --------\n");
    printf("%-10s %-10s %-20s %-20s %-20s\n",
        "shmid", "owner", "attached", "detached", "changed");
  } else if (FLAG(p)) {
    printf("------ Shared Memory Creator/Last-op --------\n");
    printf("%-10s %-10s %-10s %-10s\n",
        "shmid", "owner", "cpid", "lpid");
  } else if (FLAG(c)) {
    printf("------ Shared Memory Segment Creators/Owners --------\n");
    printf("%-10s %-10s %-10s %-10s %-10s %-10s\n",
        "shmid", "perms", "cuid", "cgid", "uid", "gid");
  } else {
    printf("------ Shared Memory Segments --------\n");
    printf("%-10s %-10s %-10s %-10s %-10s %-10s %-12s\n",
        "key", "shmid", "owner", "perms", "bytes", "nattch",
        "status");
  }

  for (i = 0; i<=max_nr; i++) {
    if ((shmid = shmctl(i, SHM_STAT, &buf))<0) continue;
    if (FLAG(c)) {
      show_creators(shmid, &buf.shm_perm);
      continue;
    }
    show_owner(shmid, &buf.shm_perm, 10);
    if (FLAG(t)) {
      show_times(buf.shm_atime, buf.shm_dtime, buf.shm_ctime);
    } else if (FLAG(p)) printf(" %-10d %-10d\n", buf.shm_cpid, buf.shm_lpid);
    else printf(" %-10o %-10zu %-10lu %-6s %-6s\n", buf.shm_perm.mode & 0777,
      buf.shm_segsz, (unsigned long)buf.shm_nattch,
      buf.shm_perm.mode & SHM_DEST ? "dest" : " ",
      buf.shm_perm.mode & SHM_LOCKED ? "locked" : " ");
  }
}

static void sem_array(void)
{
  struct seminfo info_buf;
  struct semid_ds buf;
  union semun u = {.__buf = &info_buf};
  int max_nr, i, semid;

  if (FLAG(p)) return;
  if ((max_nr = semctl(0, 0, FLAG(l) ? IPC_INFO : SEM_INFO, u))<0) {
    perror_msg("semctl");
    return;
  }

  if (FLAG(u)) {
    printf("------ Semaphore Status --------\n");
    printf("used arrays = %d\n"
        "allocated semaphores = %d\n",
        info_buf.semusz, info_buf.semaem);
    return;
  }
  if (FLAG(l)) {
    printf("------ Semaphore Limits --------\n");
    printf("max number of arrays = %d\n"
        "max semaphores per array = %d\n"
        "max semaphores system wide = %d\n"
        "max ops per semop call = %d\n"
        "semaphore max value = %d\n",
        info_buf.semmni,
        info_buf.semmsl,
        info_buf.semmns, info_buf.semopm, info_buf.semvmx);
    return;
  }

  if (FLAG(t)) {
    printf("------ Semaphore Operation/Change Times --------\n");
    printf("%-8s %-10s %-26.24s %-26.24s\n",
        "semid", "owner", "last-op", "last-changed");
  } else if (FLAG(c)) {
    printf("------ Semaphore Arrays Creators/Owners --------\n");
    printf("%-10s %-10s %-10s %-10s %-10s %-10s\n",
        "semid", "perms", "cuid", "cgid", "uid", "gid");
  } else {
    printf("------ Semaphore Arrays --------\n");
    printf("%-10s %-10s %-10s %-10s %-10s\n",
        "key", "semid", "owner", "perms", "nsems");
  }

  u.buf = &buf;
  for (i = 0; i<=max_nr; i++) {
    if ((semid = semctl(i, 0, SEM_STAT, u))<0) continue;
    if (FLAG(c)) show_creators(semid, &buf.sem_perm);
    else if (FLAG(t)) {
      show_owner(semid, &buf.sem_perm, 8);
      printf("  %-26.24s", ipc_time(buf.sem_otime, 0));
      printf(" %-26.24s\n", ipc_time(buf.sem_ctime, 0));
    } else {
      show_owner(semid, &buf.sem_perm, 10);
      printf(" %-10o %-10lu\n", buf.sem_perm.mode & 0777,
        (unsigned long)buf.sem_nsems);
    }
  }
}

static void msg_array(void)
{
  struct msginfo info_buf;
  struct msqid_ds buf;
  int max_nr, i, msqid;

  max_nr = msgctl(0, FLAG(l) ? IPC_INFO : MSG_INFO, (struct msqid_ds *)&info_buf);
  if (max_nr<0) {
    perror_msg("msgctl");
    return;
  }

  if (FLAG(u)) {
    printf("------ Messages: Status --------\n");
    printf("allocated queues = %d\n"
        "used headers = %d\n"
        "used space = %d bytes\n",
        info_buf.msgpool, info_buf.msgmap, info_buf.msgtql);
    return;
  }
  if (FLAG(l)) {
    printf("------ Messages: Limits --------\n");
    printf("max queues system wide = %d\n"
        "max size of message (bytes) = %d\n"
        "default max size of queue (bytes) = %d\n",
        info_buf.msgmni, info_buf.msgmax, info_buf.msgmnb);
    return;
  }

  if (FLAG(t)) {
    printf("------ Message Queues Send/Recv/Change Times --------\n");
    printf("%-8s %-10s %-20s %-20s %-20s\n",
        "msqid", "owner", "send", "recv", "change");
  } else if (FLAG(p)) {
    printf("------ Message Queues PIDs --------\n");
    printf("%-10s %-10s %-10s %-10s\n",
        "msqid", "owner", "lspid", "lrpid");
  } else if (FLAG(c)) {
    printf("------ Message Queues: Creators/Owners --------\n");
    printf("%-10s %-10s %-10s %-10s %-10s %-10s\n",
        "msqid", "perms", "cuid", "cgid", "uid", "gid");
  } else {
    printf("------ Message Queues --------\n");
    printf("%-10s %-10s %-10s %-10s %-12s %-12s\n",
        "key", "msqid", "owner", "perms", "used-bytes", "messages");
  }

  for (i = 0; i<=max_nr; i++) {
    if ((msqid = msgctl(i, MSG_STAT, &buf))<0) continue;
    if (FLAG(c)) {
      show_creators(msqid, &buf.msg_perm);
      continue;
    }
    show_owner(msqid, &buf.msg_perm, FLAG(t) || FLAG(p) ? 8 : 10);
    if (FLAG(t)) show_times(buf.msg_stime, buf.msg_rtime, buf.msg_ctime);
    else if (FLAG(p)) printf("  %5d     %5d\n", buf.msg_lspid, buf.msg_lrpid);
    else printf(" %-10o %-12lu %-12lu\n", buf.msg_perm.mode & 0777,
      (unsigned long)buf.msg_cbytes, (unsigned long)buf.msg_qnum);
  }
}

void ipcs_main(void)
{
  int types = FLAG(m)+FLAG(s)+FLAG(q);

  if (FLAG(i)) {
    char *end;
    long long id = estrtol(TT.i, &end, !strncasecmp(TT.i, "0x", 2) ? 16 : 10);

    if (types!=1 || FLAG(a) || FLAG(c) || FLAG(p) || FLAG(t) ||
        FLAG(l) || FLAG(u))
      help_exit("-i needs one resource type and no output format");
    if (errno || end==TT.i || *end || isspace(*TT.i) || *TT.i=='-' || id>INT_MAX)
      error_exit("invalid id: %s", TT.i);
    if (FLAG(m)) show_shm_id(id);
    else if (FLAG(s)) show_sem_id(id);
    else show_msg_id(id);
    return;
  }

  if (!types || FLAG(a)) toys.optflags |= FLAG_m|FLAG_s|FLAG_q;

  xputc('\n');
  if (FLAG(m)) {
    shm_array();
    xputc('\n');
  }
  if (FLAG(s)) {
    sem_array();
    xputc('\n');
  }
  if (FLAG(q)) {
    msg_array();
    xputc('\n');
  }
}
