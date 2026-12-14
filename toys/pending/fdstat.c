/* fdstat.c - Show file descriptor usage.
 *
 * Copyright 2026 Kim Geonwoo, Na Juhan
 *
 * No standard. Reads /proc/sys/fs/file-nr, /proc/$PID/fd, /proc/$PID/limits
 * and the /proc/net socket tables (via lib/proc.c).

USE_FDSTAT(NEWTOY(fdstat, "LtlUu:c:w#<1>100d#<1n#<1[!nU]", TOYFLAG_USR|TOYFLAG_BIN))

config FDSTAT
  bool "fdstat"
  default n
  help
    usage: fdstat [-tlLU] [-u USER] [-c NAME] [-w PERCENT] [-d SECONDS] [-n COUNT] [PID...]

    Show file descriptor (FD) usage.

    With no arguments, show system-wide FD usage (allocated/unused/max).
    With PIDs, show the number of open FDs of each process and its
    usage of the per-process limit (RLIMIT_NOFILE).

    -t	Break down FDs by type (file/pipe/device/socket/anon_inode).
        Sockets are split into tcp/udp/unix/netlink, anon_inodes into
        eventfd/epoll/inotify/timerfd/signalfd.
    -w	Warn if usage exceeds PERCENT of the limit (system or per-process)
    -d	Repeat every SECONDS. CHANGE compares the same PID or user
        with the preceding sample (- if absent).
    -L	With -d and PID or -n, flag two or more consecutive increases
    -n	Show the COUNT processes with the most open FDs
    -U	Show FD totals per user instead of per process
    -l	List each FD of PID (number, type, target)
    -u	Only count processes owned by USER (with -n or -U)
    -c	Only count processes whose command name is NAME (with -n or -U)
*/

#define FOR_fdstat
#include "toys.h"

// GLOBALS 필드는 옵션 문자열의 인자 옵션(u, c, w, d, n) 순서의 "역순"으로 나열한다.
// 인자 없는 플래그(L, t, l, U)는 GLOBALS 에 영향을 주지 않는다.
GLOBALS(
  long n, d, w;
  char *c, *u;

  // 여기부터는 옵션과 무관한 내부 상태
  int hdr;        // 프로세스 표 머리글을 이미 출력했으면 1
  long uid;       // -u USER 를 main 에서 한 번 uid 로 바꿔 둔 값
)

/* ------------------------------------------------------------------ *
 * 영역 A (나주한): 시스템 전체 FD 통계, 한도/경고, 주기 모니터링
 *   show_system, -w 사용률 경고, 프로세스별 한도, -d 주기 모니터링,
 *   -L 누수 감지
 * ------------------------------------------------------------------ */

// /proc/PID/limits 의 "Max open files" soft 한도를 반환.
// 실패 시 -1, "unlimited" 면 LONG_MAX. 0 은 실제 한도 0 이다.
// (print_row 는 -1 → "?", LONG_MAX → "-", 0 → "0" 과 사용률 "-" 로 출력)
static long fd_limit(char *pid)
{
  FILE *fp;
  char path[64], line[256], soft[64], *end;
  long limit = -1;

  // PID에 해당하는 limits 파일 경로 생성
  if (snprintf(path, sizeof(path), "/proc/%s/limits", pid)
      >= sizeof(path)) return -1;

  if (!(fp = fopen(path, "r"))) return -1;

  // 파일에서 Max open files 항목 찾기
  while (fgets(line, sizeof(line), fp)) {
    if (sscanf(line, "Max open files %63s", soft) != 1)
      continue;

    if (!strcmp(soft, "unlimited")) limit = LONG_MAX;
    else {
      errno = 0;
      limit = strtol(soft, &end, 10);
      if (errno || end == soft || *end || limit < 0 || limit == LONG_MAX)
        limit = -1;
    }
    break;
  }

  fclose(fp);
  return limit;
}

// count 가 limit 의 TT.w% 를 넘으면 경고 출력 (-w)
static void check_warn(char *name, long count, long limit)
{
  double usage;

  if (!FLAG(w) || limit <= 0 || count < 0) return;

  usage = 100.0 * count / limit;

  if (usage > TT.w)
    fprintf(stderr,
      "WARNING: %s FD usage %.1f%% exceeds %ld%% (%ld/%ld)\n",
      name, usage, TT.w, count, limit);
}

// 시스템 전체 FD 통계 출력: /proc/sys/fs/file-nr, file-max, nr_open
// -d 반복 중이면 직전 회차 대비 사용 중인 FD 의 변화량도 출력한다.
static void show_system(void)
{
  static unsigned long long previous_used;
  static int have_previous;
  char buf[128];
  unsigned long long allocated, unused, max, file_max, nr_open;
  unsigned long long used;

  if (!readfile("/proc/sys/fs/file-nr", buf, sizeof(buf)))
    perror_exit("file-nr");
  if (sscanf(buf, "%llu %llu %llu", &allocated, &unused, &max) != 3)
    error_exit("invalid file-nr");

  if (!readfile("/proc/sys/fs/file-max", buf, sizeof(buf)))
    perror_exit("file-max");
  if (sscanf(buf, "%llu", &file_max) != 1)
    error_exit("invalid file-max");

  if (!readfile("/proc/sys/fs/nr_open", buf, sizeof(buf)))
    perror_exit("nr_open");
  if (sscanf(buf, "%llu", &nr_open) != 1)
    error_exit("invalid nr_open");

  used = allocated >= unused ? allocated - unused : 0;

  printf("Allocated: %llu\n", allocated);
  printf("Unused:    %llu\n", unused);
  printf("In use:    %llu\n", used);
  printf("Max:       %llu\n", max);
  printf("file-max:  %llu\n", file_max);
  printf("nr_open:   %llu\n", nr_open);

  if (FLAG(d)) {
    if (have_previous) {
      if (used >= previous_used)
        printf("Change:    +%llu\n", used - previous_used);
      else
        printf("Change:    -%llu\n", previous_used - used);
    } else puts("Change:    first sample");

    previous_used = used;
    have_previous = 1;
  }

  if (FLAG(w) && allocated >= unused &&
      allocated - unused <= LONG_MAX && file_max <= LONG_MAX)
    check_warn("system", (long)(allocated - unused), (long)file_max);
}

// Keep only adjacent snapshots. The key is a PID, or a UID in -U mode.
struct sample {
  long id, count, change;
  int increases, reported;
};

static struct sample *prev, *curr;
static size_t nprev, ncurr;

static int cmp_sample(const void *a, const void *b)
{
  long x = ((struct sample *)a)->id, y = ((struct sample *)b)->id;

  return (x>y)-(x<y);
}

// Look up by ID, not rank. Repeating a PID on the command line must not
// advance its streak twice or emit a second alert for the same sample.
static struct sample *print_change(long id, long count)
{
  struct sample key = {.id = id}, *old = 0, *s;

  if (nprev) old = bsearch(&key, prev, nprev, sizeof(*prev), cmp_sample);
  if (!(ncurr&63)) curr = xrealloc(curr, (ncurr+64)*sizeof(*curr));
  s = curr+ncurr++;
  *s = (struct sample){.id = id, .count = count};
  if (!old) printf(" %7s", "-");
  else {
    s->change = count-old->count;
    printf(" %+7ld", s->change);
    if (s->change>0) s->increases = old->increases+1;
    if (old->reported) return 0;
    old->reported = 1;
  }

  return s;
}

static void check_leak(struct sample *s)
{
  if (s && s->increases>=2)
    printf("POSSIBLE FD LEAK: PID %ld, "
      "%d consecutive increases (%ld -> %ld)\n",
      s->id, s->increases, s->count-s->change, s->count);
}

static void next_sample(void)
{
  free(prev);
  prev = curr;
  nprev = ncurr;
  if (nprev) qsort(prev, nprev, sizeof(*prev), cmp_sample);
  curr = 0;
  ncurr = 0;
}

/* ------------------------------------------------------------------ *
 * 영역 B (김건우): 프로세스별 FD 통계
 *   show_pid, -t 종류 분류(소켓/anon_inode 세분화), -n 상위 N개,
 *   -l FD 목록, -u/-c 필터, -U 사용자별 합계
 * ------------------------------------------------------------------ */

// FD 종류. -t 출력 순서와 같게 유지한다.
enum {
  FD_FILE, FD_PIPE, FD_DEV, FD_TCP, FD_UDP, FD_UNIX, FD_NETLINK, FD_SOCK,
  FD_EVENTFD, FD_EPOLL, FD_INOTIFY, FD_TIMERFD, FD_SIGNALFD, FD_ANON,
  FD_UNKNOWN, FD_TYPES
};

// -t 출력 이름. 위 enum 순서와 같아야 한다.
static char *type_names[] = {"file", "pipe", "dev", "tcp", "udp", "unix",
  "netlink", "socket", "eventfd", "epoll", "inotify", "timerfd", "signalfd",
  "anon", "unknown"};

static int cmp_ll(const void *a, const void *b)
{
  long long x = *(long long *)a, y = *(long long *)b;

  return (x > y) - (x < y);
}

// 소켓 inode 로 tcp/udp/unix/netlink 판정 (lib/proc.c 의 proc_sock 캐시 사용)
// raw 소켓과, bind 하지 않아 커널 목록에 없는 netlink 소켓은 "socket" 이 된다.
static int sock_type(long long inode)
{
  struct proc_sock *ps = proc_sock(inode);

  if (!ps) return FD_SOCK;
  if (ps->af == AF_UNIX) return FD_UNIX;
  if (ps->af == AF_NETLINK) return FD_NETLINK;
  if (ps->type == SOCK_STREAM) return FD_TCP;
  if (ps->type == SOCK_DGRAM) return FD_UDP;

  return FD_SOCK;
}

// readlink(/proc/PID/fd/N) 결과로 FD 종류를 판정
// "socket:[inode]" 는 sock_type() 으로, "anon_inode:[name]" 은 이름으로 세분화
// 주의: inotify 만 대괄호 없이 "anon_inode:inotify" 로 나온다.
static int fd_type(char *link)
{
  char *anon[] = {"eventfd", "eventpoll", "inotify", "timerfd", "signalfd"};
  int i;

  if (strstart(&link, "socket:[")) return sock_type(atoll(link));
  if (strstart(&link, "pipe:")) return FD_PIPE;
  if (strstart(&link, "anon_inode:")) {
    if (*link == '[') link++;
    for (i = 0; i < ARRAY_LEN(anon); i++)
      if (strstart(&link, anon[i]) && (!*link || *link == ']'))
        return FD_EVENTFD+i;
    return FD_ANON;
  }
  if (strstart(&link, "/dev/")) return FD_DEV;

  return FD_FILE;
}

// proc_fds 콜백: FD 하나의 종류를 types 에 누적
// 목록은 보여도 링크는 못 읽게 막힌 프로세스가 있다 (예: systemd --user)
static void add_type(int dirfd, char *fd, void *types)
{
  ((long *)types)[readlinkat0(dirfd, fd, toybuf, sizeof(toybuf))
    ? fd_type(toybuf) : FD_UNKNOWN]++;
}

// /proc/PID/fd 의 FD 개수를 세고, types 가 있으면 종류별로 누적.
// 열 수 없으면 (없는 PID, 권한 없음) errno 를 남기고 -1 을 반환한다.
// show_pid, show_top, show_users 가 함께 쓴다.
static long count_fds(char *pid, long *types)
{
  return proc_fds(atol(pid), types ? add_type : 0, types);
}

// proc_fds 콜백: FD 한 줄 출력 (번호, fd_type 결과, readlink 대상)
// 링크를 못 읽으면 종류 unknown, 대상 "?"
static void print_fd(int dirfd, char *fd, void *unused)
{
  if (readlinkat0(dirfd, fd, toybuf, sizeof(toybuf)))
    printf("%10s  %-9s %s\n", fd, type_names[fd_type(toybuf)], toybuf);
  else printf("%10s  %-9s ?\n", fd, type_names[FD_UNKNOWN]);
}

// -l: PID 의 FD 를 번호 순으로 하나씩 출력 (proc_fds 가 번호 순서를 보장)
//           FD  TYPE      TARGET
//            0  dev       /dev/pts/0
//            3  tcp       socket:[12345]
// 그 사이 프로세스가 끝났으면 머리글만 남고 조용히 끝난다.
static void list_fds(char *pid)
{
  printf("%10s  %-9s %s\n", "FD", "TYPE", "TARGET");
  proc_fds(atol(pid), print_fd, 0);
}

// -t 분류 줄: 0 이 아닌 종류만 "이름 개수" 로 한 줄에 (print_row, show_users 공용)
//            file 5  pipe 2  tcp 30
static void print_types(long *types)
{
  int i;

  printf("%8s", "");
  for (i = 0; i < FD_TYPES; i++)
    if (types[i]) printf(" %s %ld ", type_names[i], types[i]);
  xputc('\n');
}

// 프로세스 한 줄 출력 (show_pid, show_top 공용). -t 면 types 로 분류 줄 추가.
//   PID     COMMAND            FDS    LIMIT  USE%
//   1234    nginx               42     1024    4%
//            file 5  pipe 2  tcp 30
static void print_row(char *pid, long count, long *types)
{
  char buf[64], *s;
  long limit;
  struct sample *sample = 0;

  // 프로세스 이름. 읽는 사이 프로세스가 끝났으면 "?"
  sprintf(buf, "/proc/%s/comm", pid);
  if (!readfile(buf, s = libbuf, sizeof(libbuf))) s = "?";
  chomp(s);

  if (!TT.hdr++)
    printf("%-7s %-15s %6s %8s %5s%s\n", "PID", "COMMAND", "FDS", "LIMIT",
      "USE%", FLAG(d) ? "  CHANGE" : "");
  printf("%-7s %-15s %6ld ", pid, s, count);
  // 한도 0 이면 사용률을 계산할 수 없다 (0 으로 나누기).
  if ((limit = fd_limit(pid)) > 0 && limit != LONG_MAX) {
    printf("%8ld %4ld%%", limit, count*100/limit);
  } else if (!limit) printf("%8d %5s", 0, "-");
  else printf("%8s %5s", limit<0 ? "?" : "-", limit<0 ? "?" : "-");
  if (FLAG(d)) sample = print_change(atol(pid), count);
  xputc('\n');
  if (limit != LONG_MAX) check_warn(pid, count, limit);

  if (FLAG(t)) print_types(types);
  if (FLAG(L)) check_leak(sample);
}

// 지정한 PID 하나의 FD 정보를 출력 (개수, 한도 대비 사용률, -t 분류, -l 목록)
static void show_pid(char *pid)
{
  long count, types[FD_TYPES] = {0};
  char *s;

  for (s = pid; isdigit(*s); s++);
  if (*s || s == pid) return error_msg("bad PID '%s'", pid);
  if ((count = count_fds(pid, FLAG(t) ? types : 0)) < 0) {
    if (errno == ENOENT) return error_msg("%s: no such process", pid);
    return perror_msg("%s", pid);
  }
  // -l 은 PID 마다 FD 목록이 붙으므로 블록 사이를 빈 줄로 띄우고 머리글을 다시 찍는다
  if (FLAG(l) && TT.hdr) {
    xputc('\n');
    TT.hdr = 0;
  }
  print_row(pid, count, types);
  if (FLAG(l)) list_fds(pid);
}

// /proc/PID 디렉터리 소유자 = 프로세스의 실효 uid. 프로세스가 없으면 -1.
static long proc_uid(char *pid)
{
  struct stat st;
  char buf[64];

  sprintf(buf, "/proc/%s", pid);
  return stat(buf, &st) ? -1 : st.st_uid;
}

// -u/-c 필터: 집계 대상 프로세스면 1. 필터가 없으면 항상 1.
// 확인하는 사이 프로세스가 끝났으면 0 (집계에서 빠짐).
static int match_proc(char *pid)
{
  char buf[64];

  if (FLAG(u) && proc_uid(pid) != TT.uid) return 0;
  if (FLAG(c)) {
    sprintf(buf, "/proc/%s/comm", pid);
    if (!readfile(buf, toybuf, sizeof(toybuf))) return 0;
    chomp(toybuf);
    if (strcmp(toybuf, TT.c)) return 0;
  }

  return 1;
}

// 전체 프로세스 중 FD 사용량 상위 TT.n 개 출력 (match_proc 통과한 것만)
// 원소 = (FD 수 << 32) | PID 로 모아 내림차순 정렬. PID 는 최대 2^22 라 32비트면 충분.
// 권한이 없어 못 읽은 프로세스는 개수만 세서 stderr 로 알린다 (종료 코드는 0).
static void show_top(void)
{
  long long *top = 0, c;
  long types[FD_TYPES];
  int n = 0, i, skip = 0;
  struct dirent *de;
  char pid[16];
  DIR *dir;

  if (!(dir = opendir("/proc"))) perror_exit("/proc");
  while ((de = readdir(dir))) {
    if (!isdigit(*de->d_name) || !match_proc(de->d_name)) continue;
    if ((c = count_fds(de->d_name, 0)) < 0) {
      if (errno != ENOENT) skip++;      // ENOENT: 그 사이 종료됨 → 조용히 무시
      continue;
    }
    if (!(n & 255)) top = xrealloc(top, (n+256)*sizeof(long long));
    top[n++] = (c << 32) | atol(de->d_name);
  }
  closedir(dir);

  qsort(top, n, sizeof(long long), cmp_ll);
  for (i = n-1; i >= 0 && i >= n-TT.n; i--) {
    sprintf(pid, "%lld", top[i] & 0xffffffff);
    memset(types, 0, sizeof(types));
    if (FLAG(t)) count_fds(pid, types);
    print_row(pid, top[i] >> 32, types);
  }
  if (skip) fprintf(stderr, "(%d processes not readable)\n", skip);
  free(top);
}

// -U 집계 단위: 사용자 하나의 프로세스 수, FD 합계, (-t) 종류별 합계
struct fd_user {
  long uid, procs, fds, types[FD_TYPES];
};

// FD 합계 내림차순
static int cmp_user(const void *a, const void *b)
{
  long x = ((struct fd_user *)a)->fds, y = ((struct fd_user *)b)->fds;

  return (x < y) - (x > y);
}

// -U: 사용자(uid)별 FD 합계 출력 (match_proc 통과한 것만), FD 많은 순
//   USER             PROCS      FDS
//   root                42     1234
//            file 5  pipe 2  tcp 30      (-t)
// 사용자는 보통 몇 명 안 되므로 선형 탐색으로 찾는다.
// 권한이 없어 FD 를 못 센 프로세스는 show_top 처럼 개수만 stderr 로 알린다.
static void show_users(void)
{
  struct fd_user *users = 0, *u;
  long c, uid, types[FD_TYPES];
  int n = 0, i, j, skip = 0;
  struct dirent *de;
  DIR *dir;

  if (!(dir = opendir("/proc"))) perror_exit("/proc");
  while ((de = readdir(dir))) {
    if (!isdigit(*de->d_name) || !match_proc(de->d_name)) continue;
    if ((uid = proc_uid(de->d_name)) < 0) continue;   // 그 사이 종료됨
    memset(types, 0, sizeof(types));
    if ((c = count_fds(de->d_name, FLAG(t) ? types : 0)) < 0) {
      if (errno != ENOENT) skip++;
      continue;
    }

    for (i = 0; i < n && users[i].uid != uid; i++);
    if (i == n) {
      if (!(n & 15)) users = xrealloc(users, (n+16)*sizeof(*users));
      memset(users+n++, 0, sizeof(*users));
      users[i].uid = uid;
    }
    u = users+i;
    u->procs++;
    u->fds += c;
    for (j = 0; j < FD_TYPES; j++) u->types[j] += types[j];
  }
  closedir(dir);

  qsort(users, n, sizeof(*users), cmp_user);
  for (i = 0; i < n; i++) {
    if (!TT.hdr++) printf("%-15s %6s %8s%s\n", "USER", "PROCS", "FDS",
      FLAG(d) ? "  CHANGE" : "");
    printf("%-15s %6ld %8ld", getusername(users[i].uid), users[i].procs,
      users[i].fds);
    if (FLAG(d)) print_change(users[i].uid, users[i].fds);
    xputc('\n');
    if (FLAG(t)) print_types(users[i].types);
  }
  if (skip) fprintf(stderr, "(%d processes not readable)\n", skip);
  free(users);
}

/* ------------------------------------------------------------------ *
 * 공통 (김건우): 옵션 검증과 모드 분기
 * ------------------------------------------------------------------ */

void fdstat_main(void)
{
  char **arg;

  // 옵션 조합 검증
  if ((FLAG(n) || FLAG(U)) && toys.optc)
    error_exit("-n/-U take no PID");
  if (FLAG(L) && !FLAG(d))
    error_exit("-L needs -d");
  if (FLAG(L) && !toys.optc && !FLAG(n))
    error_exit("-L needs PID or -n");
  if (FLAG(l) && !toys.optc)
    error_exit("-l needs PID");
  if ((FLAG(u) || FLAG(c)) && !FLAG(n) && !FLAG(U))
    error_exit("-u/-c need -n or -U");

  // -u 는 이름이나 숫자 uid. 매 프로세스마다 변환하지 않도록 한 번만.
  if (FLAG(u)) TT.uid = xgetuid(TT.u);

  // -d 옵션이 있으면 반복 실행
  for (;;) {
    if (FLAG(d)) {
      printf("\n--- FD snapshot ---\n");
      TT.hdr = 0;
      proc_sock_free();   // 소켓은 회차마다 바뀌므로 /proc/net 을 다시 읽게 한다
    }

    if (FLAG(n)) show_top();
    else if (FLAG(U)) show_users();
    else if (toys.optc) for (arg = toys.optargs; *arg; arg++) show_pid(*arg);
    else show_system();

    // -d 옵션이 없으면 한 번 실행 후 종료
    if (!FLAG(d)) break;
    next_sample();

    // 지정한 시간만큼 기다린 뒤 다시 실행
    fflush(stdout);
    sleep(TT.d);
  }
}
