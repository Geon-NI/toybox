/* ipcrm.c - remove System V IPC resources
 *
 * Copyright 2014 Ashwini Kumar <ak.ashwini1981@gmail.com>
 *
 * See http://pubs.opengroup.org/onlinepubs/9699919799/utilities/ipcrm.html

USE_IPCRM(NEWTOY(ipcrm, "m*M*s*S*q*Q*", TOYFLAG_USR|TOYFLAG_BIN))

config IPCRM
  bool "ipcrm"
  default n
  help
    usage: ipcrm [-m SHMID] [-q MSQID] [-s SEMID] [-M KEY] [-Q KEY] [-S KEY] ...
           ipcrm {shm|msg|sem} ID...

    Remove System V IPC resources by ID (lowercase) or key (uppercase).

    -mM Remove shared memory segment after last detach
    -qQ Remove message queue
    -sS Remove semaphore array
*/

#define FOR_ipcrm
#include "toys.h"
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/sem.h>
#include <sys/msg.h>

GLOBALS(
  struct arg_list *qkey;
  struct arg_list *qid;
  struct arg_list *skey;
  struct arg_list *sid;
  struct arg_list *mkey;
  struct arg_list *mid;
)

enum { SHM, MSG, SEM };

static void do_ipcrm(int type, int key, char *arg)
{
  char *end;
  long long n = estrtol(arg, &end, 0);
  int id, rc;

  // Linux key_t is signed, but ipcs displays all 32 bits in hex.
  if (errno || end==arg || *end || isspace(*arg) ||
      (key ? n<INT_MIN || n>UINT_MAX : *arg=='-' || n>INT_MAX)) {
    error_msg("invalid %s: %s", key ? "key" : "id", arg);
    return;
  }

  if (key) {
    if (n == IPC_PRIVATE) {
      error_msg("illegal key (%s)", arg);
      return;
    }
    if (type == SHM) id = shmget((key_t)n, 0, 0);
    else if (type == MSG) id = msgget((key_t)n, 0);
    else id = semget((key_t)n, 0, 0);
    if (id < 0) {
      perror_msg("key (%s)", arg);
      return;
    }
  } else id = n;

  if (type == SHM) rc = shmctl(id, IPC_RMID, 0);
  else if (type == MSG) rc = msgctl(id, IPC_RMID, 0);
  else rc = semctl(id, 0, IPC_RMID);
  if (rc < 0) perror_msg("%s (%s)", key ? "key" : "id", arg);
}

static void remove_list(int type, struct arg_list *keys, struct arg_list *ids)
{
  for (; keys; keys = keys->next) do_ipcrm(type, 1, keys->arg);
  for (; ids; ids = ids->next) do_ipcrm(type, 0, ids->arg);
}

void ipcrm_main(void)
{
  if (toys.optc) {
    char **args = toys.optargs;
    int type;

    if (toys.optflags) help_exit("cannot mix options and operands");
    if (!strcmp(*args, "shm")) type = SHM;
    else if (!strcmp(*args, "msg")) type = MSG;
    else if (!strcmp(*args, "sem")) type = SEM;
    else help_exit("unknown type: %s", *args);

    if (toys.optc<2) help_exit("missing id");
    while (*++args) do_ipcrm(type, 0, *args);
  } else {
    remove_list(SHM, TT.mkey, TT.mid);
    remove_list(MSG, TT.qkey, TT.qid);
    remove_list(SEM, TT.skey, TT.sid);
  }
}
