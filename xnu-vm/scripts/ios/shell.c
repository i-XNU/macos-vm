/*
XNU/Darwin userspace probe and console command interpreter.
*/

typedef unsigned long usize;
typedef unsigned int  uint;

// Darwin ARM64 BSD syscall ids, passed in register x16 to instruction SVC #0x80.
enum DarwinSyscallTable {
  SYS_READ   = 3,
  SYS_WRITE  = 4,
  SYS_OPEN   = 5,
  SYS_GETPID = 20,
  SYS_GETUID = 24,
  SYS_GETGID = 47,
  SYS_DUP2   = 90,
  SYS_MOUNT  = 167,
  SYS_SYSCTL = 202,
  SYS_POLL   = 230,
};

// Symbolic constants, assembler constants and preprocessor macros.
enum {
  STDIN_FD                  = 0,
  STDOUT_FD                 = 1,
  STDERR_FD                 = 2,
  OPEN_READ_WRITE           = 2,
  DARWIN_EINTR              = 4,
  CTL_KERN                  = 1,
  KERN_OSTYPE               = 1,
  KERN_HOSTNAME             = 10,
  KERN_OSRELEASE            = 2,
  KERN_VERSION              = 4,
  CTL_HW                    = 6,
  HW_MACHINE                = 1,
  CONSOLE_READ_RETRY_MIN_MS = 1,
  CONSOLE_READ_RETRY_MAX_MS = 32,
  MAX_CMD_LEN               = 256,
};

static long darwin_syscall(long syscall, long y0, long y1, long y2, long y3) {
  unsigned long failure;
  register long x0  __asm__("x0")  = y0;
  register long x1  __asm__("x1")  = y1;
  register long x2  __asm__("x2")  = y2;
  register long x3  __asm__("x3")  = y3;
  register long x4  __asm__("x4")  = 0;
  register long x5  __asm__("x5")  = 0;
  register long x16 __asm__("x16") = syscall;

  // Darwin sets the carry flag and returns a positive errno on failure.
  __asm__ volatile("svc #0x80\n\t"
                   "cset %w7, cs"
                   : "+r"(x0),
                     "+r"(x1),
                     "+r"(x2),
                     "+r"(x3),
                     "+r"(x4),
                     "+r"(x5),
                     "+r"(x16),
                     "=r"(failure)
                   :
                   : "cc", "memory");

  return failure ? -x0 : x0;
}

static int eq(const char* lhs, const char* rhs) {
  while (*lhs && *rhs && *lhs == *rhs) {
    ++lhs;
    ++rhs;
  }
  return *lhs == *rhs;
}

static void write_console(const char* text, usize size) {
  long bytes;
  while (size) {
    bytes = darwin_syscall(SYS_WRITE, STDOUT_FD, (long)text, size, 0);
    if (bytes == -DARWIN_EINTR) // EINTR: retry the unwritten bytes.
      continue;
    if (bytes <= 0)
      return;
    text += bytes;
    size -= bytes;
  }
}

static void print(const char* txt) {
  usize len = 0;

  while (txt[len])
    ++len;

  write_console(txt, len);
}

static void println(const char* txt) {
  print(txt);
  write_console("\n", 1);
}

static void print_number(unsigned long value) {
  char digits[24];
  uint index = sizeof(digits);

  do {
    digits[--index] = '0' + value % 10;
    value /= 10;
  } while (value);

  write_console(digits + index, sizeof(digits) - index);
}

static void print_ids() {
  print("pid=");
  print_number(darwin_syscall(SYS_GETPID, 0, 0, 0, 0));
  print(" uid=");
  print_number(darwin_syscall(SYS_GETUID, 0, 0, 0, 0));
  print(" gid=");
  print_number(darwin_syscall(SYS_GETGID, 0, 0, 0, 0));
  print("\n");
}

static void attach_console() {
  long console = darwin_syscall(SYS_OPEN, (long)"/dev/console", OPEN_READ_WRITE, 0, 0);

  if (console < 0) {
    darwin_syscall(SYS_MOUNT, (long)"devfs", (long)"/dev", 0, 0);
    console = darwin_syscall(SYS_OPEN, (long)"/dev/console", OPEN_READ_WRITE, 0, 0);
  }
  if (console >= 0) {
    for (int fd = STDIN_FD; fd <= STDERR_FD; ++fd) {
      darwin_syscall(SYS_DUP2, console, fd, 0, 0);
    }
  }
}

static uint read_cmd(char* cmd, uint len) {
  char character;
  long status;

  uint retry_ms = CONSOLE_READ_RETRY_MIN_MS;
  uint idx      = 0;

  while (idx + 1 < len) {
    status = darwin_syscall(SYS_READ, STDIN_FD, (long)&character, 1, 0);
    if (status <= 0) {
      if (status != -DARWIN_EINTR) {
        // With no descriptors, poll sleeps even on EOF or a persistent read error.
        darwin_syscall(SYS_POLL, 0, 0, retry_ms, 0);
        if (retry_ms < CONSOLE_READ_RETRY_MAX_MS)
          retry_ms *= 2;
      }
      continue;
    }
    retry_ms = CONSOLE_READ_RETRY_MIN_MS;

    if (character == '\r' || character == '\n')
      break;

    cmd[idx++] = character;
  }

  cmd[idx] = '\0';

  return idx;
}

static void print_sysinfo() {
  char ostype[256];
  char hostname[256];
  char osrelease[256];
  char version[256];
  char machine[256];
  long status;
  // SYS_SYSCTL changes the size to the number of bytes returned by the kernel.
  usize ostype_size    = sizeof(ostype);
  usize hostname_size  = sizeof(hostname);
  usize osrelease_size = sizeof(osrelease);
  usize version_size   = sizeof(version);
  usize machine_size   = sizeof(machine);

  // Management Information Base
  int mib_ostype[]    = {CTL_KERN, KERN_OSTYPE};
  int mib_hostname[]  = {CTL_KERN, KERN_HOSTNAME}; // hostname is likely empty.
  int mib_osrelease[] = {CTL_KERN, KERN_OSRELEASE};
  int mib_version[]   = {CTL_KERN, KERN_VERSION};
  int mib_machine[]   = {CTL_HW,   HW_MACHINE};

  status = darwin_syscall(SYS_SYSCTL,
                          (long)mib_ostype,
                          2,
                          (long)ostype,
                          (long)&ostype_size);
  if (status == 0)
    println(ostype);

  status = darwin_syscall(SYS_SYSCTL,
                          (long)mib_hostname,
                          2,
                          (long)hostname,
                          (long)&hostname_size);
  if (status == 0)
    println(hostname);

  status = darwin_syscall(SYS_SYSCTL,
                          (long)mib_osrelease,
                          2,
                          (long)osrelease,
                          (long)&osrelease_size);
  if (status == 0)
    println(osrelease);

  status = darwin_syscall(SYS_SYSCTL,
                          (long)mib_version,
                          2,
                          (long)version,
                          (long)&version_size);
  if (status == 0)
    println(version);

  status = darwin_syscall(SYS_SYSCTL,
                          (long)mib_machine,
                          2,
                          (long)machine,
                          (long)&machine_size);
  if (status == 0)
    println(machine);
}

static void exec_cmd(const char* line, uint size) {
  if (eq(line, "id"))
    print_ids();
  else if (eq(line, "help"))
    print("Usage: $ id, echo <text>, uname, help\n");
  else if (eq(line, "uname"))
    print_sysinfo();
  else if (size >= 5 && line[0] == 'e' && line[1] == 'c' &&
                        line[2] == 'h' && line[3] == 'o' && line[4] == ' ')
    println(line + 5);
  else if (size)
    print("Unknown command.\n");
}

__attribute__((noreturn)) void shell_main() {
  char cmd[MAX_CMD_LEN];
  uint size;

  attach_console();
  print("Reached userspace as PID 1.\n");
  print_sysinfo();
  print_ids();
  print("Available commands: id, echo, help and uname.\n");

  // PID 1 must remain alive even when the terminal receives no input.
  for (;;) {
    print("xnu# ");
    size = read_cmd(cmd, sizeof(cmd));
    exec_cmd(cmd, size);
  }
}

// The kernel/dyld entry ABI needs no C runtime initialization for this probe.
__asm__(".text\n.globl _start\n.p2align 2\n_start:\n b _shell_main\n");
