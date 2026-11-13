// Add: '-DDEBUG_USERSPACE_MODE' after -O0 in the clang's compile options.
.text
.p2align 2
.globl _lldb_entry
_lldb_entry:
#ifdef DEBUG_USERSPACE_MODE
  adrp x9, _start@PAGE
  add  x9, x9, _start@PAGEOFF
  mov  x10, #0x0
Lwait:
  cbz  x10, Lwait
#endif
  b    _start
