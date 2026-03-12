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

#ifndef __VIRAL_H__
#define __VIRAL_H__

#include <psp2/types.h>
#include <stdint.h>

typedef struct {
    uint32_t on;
    uint32_t off;
} irpulse_t;

#ifdef __cplusplus
extern "C"
{
#endif

  int libviral_start(void);
  int libviral_stop(void);

  int libviral_device_connected(void);

  int libviral_send_pulses(uint32_t freq, const irpulse_t* pulses, int size);
  int libviral_send_nec(uint32_t code);
  int libviral_read_data(unsigned char *buf, int size);

#ifdef __cplusplus
}
#endif

#endif // __VIRAL_H__
