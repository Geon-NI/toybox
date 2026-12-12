/* sysctl.c - A utility to read and manipulate the sysctl parameters.
 *
 * Copyright 2014 Bilal Qureshi <bilal.jmi@gmail.com>
 * Copyright 2014 Kyungwan Han <asura321@gmail.com>
 *
 * No Standard

USE_SYSCTL(NEWTOY(sysctl, "^(system)neNqwpaA[!ap][!aq][!aw][+aA]", TOYFLAG_SBIN))

config SYSCTL
  bool "sysctl"
  default y
  help
    usage: sysctl [-aeNnqw] [--system | -p [FILE] | KEY[=VALUE]...]

    Read/write system control data (under /proc/sys).

    -a	Show all values
    -e	Don't warn about unknown keys
    -N	Don't print key values
    -n	Don't print key names
    -p	Read values from FILE (default /etc/sysctl.conf)
    -q	Don't show value after write
    -w	Only write values (object to reading)
    --system	Load .conf files in sysctl.d by name, then /etc/sysctl.conf
*/
#define FOR_sysctl
#include "toys.h"

// Null terminate at =, return value
static char *split_key(char *key)
{
  char *value = strchr(key, '=');

  if (value) *(value++)=0;

  return value;
}

static void replace_char(char *str, char old, char new)
{
  for (; *str; str++) if (*str == old) *str = new;
}

static void key_error(char *key)
{
  if (errno != ENOENT) perror_msg("key '%s'", key);
  else if (!FLAG(e)) error_msg("unknown key '%s'", key);
}

static int write_key(char *path, char *key, char *value)
{
  int fd = open(path, O_WRONLY);

  if (fd < 0 || writeall(fd, value, strlen(value)) < 0) {
    key_error(key);
    if (fd >= 0) close(fd);

    return 0;
  }
  xclose(fd);

  return 1;
}

// Display all keys under a path
static int do_show_keys(struct dirtree *dt)
{
  char *path, *data, *key;

  if (!dirtree_notdotdot(dt)) return 0; // Skip . and ..
  if (S_ISDIR(dt->st.st_mode)) return DIRTREE_RECURSE;

  path = dirtree_path(dt, 0);
  data = readfile(path, 0, 0);
  replace_char(key = path + 10, '/', '.'); // skip "/proc/sys/"
  if (!data) key_error(key);
  else {
    // Print the parts that aren't switched off by flags.
    if (!FLAG(n)) xprintf("%s", key);
    if (!FLAG(N) && !FLAG(n)) xprintf(" = ");
    for (key = data+strlen(data); key > data && isspace(*--key); *key = 0);
    if (!FLAG(N)) xprintf("%s", data);
    if (!FLAG(N) || !FLAG(n)) xputc('\n');
  }

  free(data);
  free(path);

  return 0;
}

// Read/write entries under a key. Accepts "key=value" in key if !value
static void process_key(char *key, char *value)
{
  char *path;

  if (!value) value = split_key(key);
  if (FLAG(w) && !value) return error_msg("'%s' not key=value", key);
  path = xmprintf("/proc/sys/%s", key);
  replace_char(path, '.', '/');
  // Note: failure to assign to a non-leaf node suppresses the display.
  if (!(value && (!write_key(path, key, value) || FLAG(q)))) {
    if (!access(path, R_OK)) dirtree_read(path, do_show_keys);
    else key_error(key);
  }
  free(path);
}

// Share the -p parser with --system. Only system files are optional.
static void load_file(char *path)
{
  FILE *fp;
  char *line = 0, *key, *val;
  size_t size = 0;
  ssize_t len;

  if (!FLAG(system)) fp = xfopen(path, "r");
  else {
    struct stat st;

    // A symlink to /dev/null masks a lower priority file. Avoid FIFOs too.
    if (!stat(path, &st) && !S_ISREG(st.st_mode)) return;
    if (!(fp = fopen(path, "r"))) {
      if (errno != ENOENT) perror_msg("%s", path);

      return;
    }
  }
  while ((len = getline(&line, &size, fp)) != -1) {
    key = line;
    while (isspace(*key)) key++;
    if (*key == '#' || *key == ';' || !*key) continue;
    while (len && isspace(line[len-1])) line[--len] = 0;
    if (*key == '=' || !(val = split_key(key))) {
      error_msg("'%s' not key=value", key);
      continue;
    }

    // Trim whitespace around =
    len = (val-line)-1;
    while (len && isspace(line[len-1])) line[--len] = 0;
    while (isspace(*val)) val++;
    process_key(key, val);
  }
  if (ferror(fp)) perror_msg("%s", path);
  free(line);
  fclose(fp);
}

static void load_system(void)
{
  char *dirs[] = {"/etc/sysctl.d", "/run/sysctl.d", "/usr/local/lib/sysctl.d",
                  "/usr/lib/sysctl.d", "/lib/sysctl.d"};
  struct arg_list *files = 0, **pp, *file;
  int i;

  // Visit directories in priority order, keeping the first of each name.
  for (i = 0; i<ARRAY_LEN(dirs); i++) {
    DIR *dir = opendir(dirs[i]);
    struct dirent *de;

    if (!dir) {
      if (errno != ENOENT) perror_msg("%s", dirs[i]);
      continue;
    }
    while (errno = 0, (de = readdir(dir))) {
      char *name = de->d_name, *ext = strrchr(name, '.');
      int cmp = 1;

      if (!ext || strcmp(ext, ".conf")) continue;
      // Insert by basename, independent of directory and readdir order.
      for (pp = &files; *pp; pp = &(*pp)->next)
        if ((cmp = strcmp(name, getbasename((*pp)->arg))) <= 0) break;
      if (!cmp) continue;
      file = xmalloc(sizeof(*file));
      file->arg = xmprintf("%s/%s", dirs[i], name);
      file->next = *pp;
      *pp = file;
    }
    if (errno) perror_msg("%s", dirs[i]);
    closedir(dir);
  }
  while ((file = llist_pop(&files))) {
    load_file(file->arg);
    llist_free_arg(file);
  }
  load_file("/etc/sysctl.conf");
}

void sysctl_main()
{
  char **args = 0;

  if (FLAG(system)) {
    if (FLAG(a) || FLAG(p) || toys.optc) help_exit("bad --system arguments");
    load_system();
  } else if (FLAG(a)) dirtree_read("/proc/sys", do_show_keys);
  else if (FLAG(p)) load_file(*toys.optargs ?: "/etc/sysctl.conf");

  // Loop through arguments, displaying or assigning as appropriate
  else {
    if (!*toys.optargs) help_exit("Needs 1 arg");
    for (args = toys.optargs; *args; args++) process_key(*args, 0);
  }
}
