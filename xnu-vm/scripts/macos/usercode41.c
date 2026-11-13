/*
 * Small serial console program that queries the guest in-memory locally
 * through libc.
 */

/* Declarations for the macOS arm64 ABI used by the Linux build. */
#include <stddef.h>

/* The stdio macros resolve to these libSystem stream pointers. */
typedef struct __sFILE FILE;
extern FILE*   __stdinp;
extern FILE*   __stdoutp;
#define stdin  __stdinp
#define stdout __stdoutp

/* Match the macOS ABI for uname() to fill the fields in place. */
struct utsname {
  char sysname[256];
  char nodename[256];
  char release[256];
  char version[256];
  char machine[256];
};

int    fflush(FILE*        stream);
char*  fgets(char*         s, int size, FILE* stream);
void   perror(const char*  s);
int    printf(const char*  fmt, ...);
int    puts(const char*    s);
int    strcmp(const char*  s1, const char* s2);
size_t strcspn(const char* s,  const char* reject);
int    uname(struct utsname* name);

static void print_uname() {
  struct utsname name;

  if (uname(&name) != 0) {
    perror("uname");
    return;
  }

  printf("%s %s %s %s %s\n", name.sysname, name.nodename, name.release,
                             name.version, name.machine);
}

int main() {
  char cmd[128];

  puts("Available commands: uname, help, exit.");
  puts("Type help for commands.");
  for (;;) {
    printf("usercode41> ");
    fflush(stdout);
    if (!fgets(cmd, sizeof(cmd), stdin))
      return 0;

    cmd[strcspn(cmd, "\r\n")] = '\0';
    if (strcmp(cmd, "exit") == 0)
      return 0;
    if (strcmp(cmd, "uname") == 0)
      print_uname();
    else if (strcmp(cmd, "help") == 0)
      puts("$ uname, help, exit");
    else if (cmd[0])
      puts("Unknown command. Type help.");
  }
}

/* The kernel/dyld entry ABI needs no C runtime initialization for this probe. */
__asm__(".text\n.globl _start\n.p2align 2\n_start:\n b _main\n");
