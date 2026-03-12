/*
  VIRAL

  Copyright (c) 2025 Cat (Ivan Epifanov)

  Permission is hereby granted, free of charge, to any person obtaining
  a copy of this software and associated documentation files (the
  "Software"), to deal in the Software without restriction, including
  without limitation the rights to use, copy, modify, merge, publish,
  distribute, sublicense, and/or sell copies of the Software, and to
  permit persons to whom the Software is furnished to do so, subject to
  the following conditions:

  The above copyright notice and this permission notice shall be included
  in all copies or substantial portions of the Software.

  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
  EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
  MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
  IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
  CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
  TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
  SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#ifndef __UTILS_H__
#define __UTILS_H__

#include <psp2kern/kernel/cpu.h>
#include <psp2kern/kernel/debug.h>
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysclib.h>
#include <stdint.h>

#ifndef NDEBUG
#define _error_return(code, str)                                                                                       \
  do                                                                                                                   \
  {                                                                                                                    \
    ksceDebugPrintf("0x%08X %s\n", code, str);                                                                                      \
    EXIT_SYSCALL(state);                                                                                               \
    return code;                                                                                                       \
  } while (0);

#define trace(...) ksceKernelDelayThread(5000);ksceDebugPrintf(__VA_ARGS__)

#else
#define _error_return(code, str)                                                                                       \
  do                                                                                                                   \
  {                                                                                                                    \
    EXIT_SYSCALL(state);                                                                                               \
    return code;                                                                                                       \
  } while (0);

#define trace(...)

#endif

#define MIN(a, b)  ((a) < (b) ? (a) : (b))
#define MAX(a, b)  ((a) > (b) ? (a) : (b))


#endif // __UTILS_H__