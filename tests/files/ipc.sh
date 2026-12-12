# Run each IPC fixture in a fresh namespace. A dedicated docker run --ipc=private
# can instead explicitly supply its own /proc/self/ns/ipc link (no unshare).
IPC_SKIP=
IPC_NS="/usr/bin/unshare -i"
[ "$(id -u)" = 0 ] || IPC_NS="/usr/bin/unshare -ri"
if [ -f /.dockerenv ] && [ -n "$TOYBOX_TEST_IPC_PRIVATE" ] &&
   [ "$TOYBOX_TEST_IPC_PRIVATE" = "$(readlink /proc/self/ns/ipc)" ]
then
  IPC_NS=
elif ! $IPC_NS true 2>/dev/null
then
  IPC_SKIP="cannot unshare IPC namespace"
fi
[ -x /usr/bin/ipcrm ] && [ -r /proc/sysvipc/shm ] && command -v cc >/dev/null ||
  IPC_SKIP="need cc, util-linux ipcrm and /proc/sysvipc"

# A private key for ID tests, an exclusive high-bit key for key tests.
if [ -z "$IPC_SKIP" ]; then
  cc -x c -o mkipc - <<'EOF' || exit 1
#include <sys/shm.h>
#include <sys/msg.h>
#include <sys/sem.h>
#include <stdio.h>

int main(int argc, char **argv)
{
  key_t key = argc>2 ? (key_t)0x80000001 : IPC_PRIVATE;
  int flags = IPC_CREAT|IPC_EXCL|0600, id;

  if (*argv[1]=='m') id = shmget(key, 4096, flags);
  else if (*argv[1]=='q') id = msgget(key, flags);
  else id = semget(key, 2, flags);
  if (id<0) {
    perror("create IPC");
    return 1;
  }
  printf("%d\n", id);
  return 0;
}
EOF
else
  echo "$CMDNAME: $IPC_SKIP" >&2
fi

# $0 is the absolute Toybox command. Check removal independently of Toybox.
ipc_test()
{
  local opt=$2 type=$3 key=$4 arg=$6 script='
    opt=$1 type=$2 arg=$4
    id=$(./mkipc "$opt" $3)
    trap "/usr/bin/ipcrm -$opt $id 2>/dev/null || :" EXIT
    present() {
      awk -v id="$id" "NR>1 && \$2==id {found=1} END {print found+0}" \
        /proc/sysvipc/"$type"
    }
    [ "$(present)" = 1 ]
  '"$5"'
    if [ "$(present)" = 1 ]; then /usr/bin/ipcrm -"$opt" "$id"; fi
    [ "$(present)" = 0 ]
    trap - EXIT
    echo ok'
  [ -z "$IPC_SKIP" ] || SKIP=1
  testing "$1" '$IPC_NS bash -ec "$script" "$C" "$opt" "$type" "$key" "$arg"' "ok\n" "" ""
}
