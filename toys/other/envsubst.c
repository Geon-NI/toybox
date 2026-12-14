/* envsubst.c - Substitute environment variables in text.
 *
 * See GNU gettext, "Invoking the envsubst program".

USE_ENVSUBST(NEWTOY(envsubst, ">1v(variables)", TOYFLAG_USR|TOYFLAG_BIN))

config ENVSUBST
  bool "envsubst"
  default y
  help
    usage: envsubst [-v] [SHELL-FORMAT]

    Copy stdin to stdout, replacing $VAR and ${VAR} with their environment
    values (empty if unset). With SHELL-FORMAT, only substitute variables
    referenced in that string. No shell commands are executed.

    -v, --variables	List variable names in SHELL-FORMAT, ignoring stdin
*/

#define FOR_envsubst
#include "toys.h"

GLOBALS(
  char **names;
  size_t count;
)

// Read SHELL-FORMAT if supplied, otherwise read stdin (including NUL bytes).
static int next_char(char **s)
{
  if (!*s) return getchar();
  if (!**s) return EOF;

  return (unsigned char)*(*s)++;
}

// Use the same variable syntax to collect names and to substitute values.
static void scan(char *format)
{
  size_t size = 64, len;
  char *name = xmalloc(size), *value;
  int c = next_char(&format), brace;

  while (c != EOF) {
    if (c != '$') {
      if (!format) xputc(c);
      c = next_char(&format);
      continue;
    }
    c = next_char(&format);
    brace = (c == '{');
    if (brace) c = next_char(&format);

    // Shell variable names are ASCII, independent of the current locale.
    len = 0;
    while (c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
           || (len && c >= '0' && c <= '9')) {
      if (len == size-1) {
        if (size > LONG_MAX/2) error_exit("variable name too long");
        name = xrealloc(name, size *= 2);
      }
      name[len++] = c;
      c = next_char(&format);
    }
    name[len] = 0;

    // Keep the first unmatched byte for the next iteration (e.g. $$VAR).
    if (!len || (brace && c != '}')) {
      if (!format) xprintf("$%s%s", brace ? "{" : "", name);
      continue;
    }
    if (brace) c = next_char(&format);

    if (format) {
      if (FLAG(v)) xputs(name);
      else {
        if (!(TT.count&15))
          TT.names = xrealloc(TT.names, (TT.count+16)*sizeof(char *));
        TT.names[TT.count++] = xstrdup(name);
      }
    } else if (toys.optc && (!TT.count ||
               !bsearch(&name, TT.names, TT.count, sizeof(char *), qstrcmp)))
      xprintf(brace ? "${%s}" : "$%s", name);
    else if ((value = getenv(name))) xprintf("%s", value);
  }
  free(name);
}

void envsubst_main(void)
{
  if (FLAG(v) && !toys.optc) help_exit("needs SHELL-FORMAT");
  if (toys.optc) scan(*toys.optargs);
  if (FLAG(v)) return;

  // Only substitution needs a sorted list. -v keeps duplicates in input order.
  if (TT.count) qsort(TT.names, TT.count, sizeof(char *), qstrcmp);
  scan(0);
  if (ferror(stdin)) perror_msg("stdin");
  while (TT.count) free(TT.names[--TT.count]);
  free(TT.names);
}
