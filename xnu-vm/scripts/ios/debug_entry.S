// Add: '-DWAIT_FOR_LLDB' after -O0 in the clang's compile options.
.text
.p2align 2
.globl _lldb_entry
_lldb_entry:
#ifdef WAIT_FOR_LLDB
  adrp x9, _start@PAGE
  add  x9, x9, _start@PAGEOFF
  mov  x10, #0
Lwait:
  cbz  x10, Lwait
#endif
  b    _start
