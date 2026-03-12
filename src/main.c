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

#include "viral.h"
#include "utils.h"
#include "compat.h"
#include "str.h"

#include <psp2kern/kernel/cpu.h>
#include <psp2kern/kernel/debug.h>
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/suspend.h>
#include <psp2kern/kernel/sysclib.h>
#include <psp2kern/kernel/sysmem/data_transfers.h>
#include <psp2kern/kernel/threadmgr/event_flags.h>
#include <psp2kern/usbd.h>
#include <psp2kern/usbserv.h>
#include <string.h>
#include <stdlib.h>

#define EVF_SEND 1
#define EVF_RECV 2
#define EVF_CTRL 4

SceUID transfer_ev;

static uint8_t started = 0;
static uint8_t plugged = 0;
static int transferred = 0;
static int transferredr = 0;

typedef struct
{
  /* Endpoints */
  SceUID in_pipe_id;
  SceUID out_pipe_id;
  SceUID control_pipe_id;
  unsigned char buffer[64] __attribute__((aligned(64)));
} IrDevice;

static uint8_t
        c_transmit[] = {-1, -1, -1, -1},
        c_learn[]    = {-2, -2, -2, -2},
        c_stop[]     = {-3, -3, -3, -3},
        c_identify[] = {-4, -4, -4, -4},
        c_serial[]   = {-5, -5, -5, -5};


static IrDevice ctx;

static int _init_ctx()
{
  ctx.in_pipe_id        = 0;
  ctx.out_pipe_id       = 0;
  ctx.control_pipe_id   = 0;

  memset(ctx.buffer, 0, 64);

  return 0;
}


// Utils
static uint8_t
mangle(uint8_t value)
{
        uint8_t reversed = 0;
        for (int i = 0; i < 8; i++) {
                reversed = (reversed << 1) | (value & 1);
                value >>= 1;
        }
        return ~reversed;
}

static uint8_t
checksum(const uint8_t *b, size_t len)
{
        uint32_t sum = 0;
        for (size_t i = 0; i < len; i++)
                sum += b[i];
        return mangle((sum & 0xF0) | ((sum >> 8) & 0x0F));
}


static inline uint8_t
pulse_equal(const irpulse_t* a, const irpulse_t* b)
{
    return a->on == b->on && a->off == b->off;
}

static size_t
decode_learned_direct(const uint8_t *b, size_t b_len, irpulse_t *pulses)
{
    size_t pulses_len = 0;
    for (size_t i = 0; i < b_len;)
    {
        irpulse_t *pulse = &pulses[pulses_len++];
        while (b[i] == 0xff) {
          pulse->on += 4080;
          if (++i == b_len)
            return pulses_len--;
        }

        pulse->on += b[i++] * 16;

        // Who cares, presumably it stays off.
        if (i == b_len)
          break;

        while (b[i] == 0xff) {
          pulse->off += 4080;
          if (++i == b_len)
            return pulses_len--;
        }
        pulse->off += b[i++] * 16;
    }
    return pulses_len;
}

static size_t
decode_learned_size(const uint8_t *b, size_t b_len)
{
    size_t pulses_len = 0;
    for (size_t i = 0; i < b_len;)
    {
        pulses_len++;
        while (b[i] == 0xff) {
          if (++i == b_len)
            return pulses_len--;
        }

        i++;

        if (i == b_len)
          break;

        while (b[i] == 0xff) {
          if (++i == b_len)
            return pulses_len--;
        }
        i++;
    }
    return pulses_len;
}


static irpulse_t *
decode_learned(const str_t *code, size_t *len)
{
    if (!(*len = decode_learned_size((const uint8_t *) code->str, code->len)))
    {
        return NULL;
    }

    // This conveniently has an upper bound.
    irpulse_t *pulses = malloc((*len + 1) * sizeof(irpulse_t));

    if (!(*len = decode_learned_direct((const uint8_t *) code->str, code->len, pulses)))
    {
      free(pulses);
      return NULL;
    }
    return pulses;
}

static void
compress_value(unsigned value, str_t *encoded)
{
    if (value <= 2032) {
        uint8_t v = value / 16. + .5;
        str_pack_u8(encoded, MAX(2, v));
    } else {
        do {
            uint8_t v = value & 0x7f;
            if ((value >>= 7))
                v |= 0x80;
            str_pack_u8(encoded, v);
        } while (value);
    }
}

static void
compress_pulses(const irpulse_t *pulses, size_t len, str_t *encoded)
{
        uint32_t counts[len];
        memset(counts, 0, sizeof counts);
        for (size_t i = 0; i < len; i++)
            for (size_t k = 0; k < len; k++)
                if (pulse_equal(&pulses[i], &pulses[k]))
                    counts[i]++;

        irpulse_t p1 = {}, p2 = {};
        size_t top1 = 0, top2 = 0;
        for (size_t i = 0; i < len; i++)
                if (counts[i] > counts[top1])
                        p1 = pulses[top1 = i];
        for (size_t i = 0; i < len; i++)
                if (counts[i] < counts[top1] &&
                        counts[i] > counts[top2])
                        p2 = pulses[top2 = i];
                else if (counts[top2] == counts[top1])
                        p2 = pulses[top2 = i];

        // Although I haven't really tried it, something tells me that
        // this will work even in the degenerated case of len <= 2.
        // XXX: The receiver might not like multibyte values here,
        //   Ocrustar also oddly replaces 0xff with 0xfe for these fields.
        compress_value(p2.on, encoded);
        compress_value(p2.off, encoded);
        compress_value(p1.on, encoded);
        compress_value(p1.off, encoded);
        str_pack_u8(encoded, -1);
        str_pack_u8(encoded, -1);
        str_pack_u8(encoded, -1);

        for (size_t i = 0; i < len; i++) {
                if (pulse_equal(&pulses[i], &p1)) {
                        str_pack_u8(encoded, 0);
                } else if (pulse_equal(&pulses[i], &p2)) {
                        str_pack_u8(encoded, 1);
                } else {
                        compress_value(pulses[i].on, encoded);
                        compress_value(pulses[i].off, encoded);
                }
        }
}

static irpulse_t *
_encode_nec_byte(irpulse_t *p, uint8_t byte)
{
    for (int i = 7; i >= 0; i--)
    {
        *p++ = (irpulse_t){.on = 600, .off = ((byte >> i) & 1) ? 1600 : 600};
    }
    return p;
}

static irpulse_t *
_encode_nec(uint32_t code)
{
    // The timings seem to be rather tolerant.
    irpulse_t *pulses = calloc(34, sizeof *pulses), *p = pulses;
    *p++ = (irpulse_t) {.on = 9000, .off = 4500};
    p = _encode_nec_byte(p, (code >> 24) & 0xFF);
    p = _encode_nec_byte(p, (code >> 16) & 0xFF);
    p = _encode_nec_byte(p, (code >> 8) & 0xFF);
    p = _encode_nec_byte(p, (code) & 0xFF);
    *p++ = (irpulse_t) {.on = 560, .off = 45000};
    return pulses;
}


// USB

int libviral_probe(int device_id);
int libviral_attach(int device_id);
int libviral_detach(int device_id);

static const SceUsbdDriver libviralDriver = {
    .name   = "libviral",
    .probe  = libviral_probe,
    .attach = libviral_attach,
    .detach = libviral_detach,
};

static int libviral_sysevent_handler(int resume, int eventid, void *args, void *opt)
{
  if (resume && started)
  {
    ksceUsbServMacSelect(2, 0); // re-set host mode
    // TODO: re-enable ecchi
  }
  return 0;
}

static void _callback_control(int32_t result, int32_t count, void *arg)
{
  trace("config cb result: %08x, count: %d\n", result, count);
  ksceKernelSetEventFlag(transfer_ev, EVF_CTRL);
}

static void _callback_send(int32_t result, int32_t count, void *arg)
{
  trace("send cb result: %08x, count: %d\n", result, count);
  if (result == 0)
    *(int *)arg = count;
  ksceKernelSetEventFlag(transfer_ev, EVF_SEND);
}

static void _callback_recv(int32_t result, int32_t count, void *arg)
{
  trace("recv cb result: %08x, count: %d\n", result, count);
  if (result == 0)
    *(int *)arg = count;

  ksceKernelSetEventFlag(transfer_ev, EVF_RECV);
}

static int _control_transfer(int rtype, int req, int val, int idx, void *data, int len)
{
  SceUsbdDeviceRequest _dr;
  _dr.bmRequestType = rtype; // (0x02 << 5)
  _dr.bRequest      = req;
  _dr.wValue        = val;
  _dr.wIndex        = idx;
  _dr.wLength       = len;

  int ret = ksceUsbdControlTransfer(ctx.control_pipe_id, &_dr, data, _callback_control, NULL);
  if (ret < 0)
    return ret;
  trace("waiting ef (cfg)\n");
  ksceKernelWaitEventFlag(transfer_ev, EVF_CTRL, SCE_EVENT_WAITCLEAR_PAT | SCE_EVENT_WAITAND, NULL, 0);
  return 0;
}

static int _send(unsigned char *request, unsigned int length)
{
  transferred = 0;
  memcpy(ctx.buffer, request, length);
  // transfer
  trace("sending ", request);
  for (int i = 0; i< length; i++)
  {
    trace("0x%02X ", ctx.buffer[i]);
  }
  trace("\n");

  int ret = ksceUsbdBulkTransfer(ctx.out_pipe_id, ctx.buffer, length, _callback_send, &transferred);
  trace("send 0x%08x\n", ret);
  if (ret < 0)
    return ret;
  // wait for eventflag
  trace("waiting ef (send)\n");
  ksceKernelWaitEventFlag(transfer_ev, EVF_SEND, SCE_EVENT_WAITCLEAR_PAT | SCE_EVENT_WAITAND, NULL, 0);
  trace("transferrex: 0x%08x\n", transferred);
  return transferred;
}

static int _recv()
{
  transferredr = 0;
  memset(ctx.buffer, 0, 64);
  int ret = ksceUsbdBulkTransfer(ctx.in_pipe_id, ctx.buffer, 64, _callback_recv, &transferredr);

  if (ret < 0)
    return ret;
  // wait for eventflag
  trace("waiting ef (recv)\n");
  ksceKernelWaitEventFlag(transfer_ev, EVF_RECV, SCE_EVENT_WAITCLEAR_PAT | SCE_EVENT_WAITAND, NULL, 0);
  trace("transferrex: 0x%08x\n", transferredr);
  return transferredr;
}

static int _identify()
{
    int ret = _send(c_identify, sizeof(c_identify));
    if (ret <= 0)
    {
      trace("device busy or not supported: 0x%08x", ret);
      return ret;
    }

    ret = _recv();
    if (ret != 6 || memcmp(ctx.buffer, c_identify, sizeof(c_identify)) || ctx.buffer[4] != 0x70 || ctx.buffer[5] != 0x01)
    {
        trace("device busy or not supported: 0x%08x\n", ret);
        trace("0x%02x 0x%02x 0x%02x 0x%02x 0x%02x 0x%02x\n", ctx.buffer[0], ctx.buffer[1], ctx.buffer[2], ctx.buffer[3], ctx.buffer[4], ctx.buffer[5]);
        return -1;
    }
    return 0;
}

/*
 *  Driver
 */

int libviral_probe(int device_id)
{
  SceUsbdDeviceDescriptor *device;
  trace("probing device: %x\n", device_id);
  device = (SceUsbdDeviceDescriptor *)ksceUsbdScanStaticDescriptor(device_id, 0, SCE_USBD_DESCRIPTOR_DEVICE);
  if (device)
  {
    trace("vendor: %04x\n", device->idVendor);
    trace("product: %04x\n", device->idProduct);

    if (device->idVendor == 0x045c && (device->idProduct == 0x0134 || device->idProduct == 0x0134 ))
    {
        trace("found elksmart ir\n");
        return SCE_USBD_PROBE_SUCCEEDED;
    }
  }
  return SCE_USBD_PROBE_FAILED;
}

int libviral_attach(int device_id)
{
  trace("attaching device: %x\n", device_id);
  SceUsbdDeviceDescriptor *device;

  device = (SceUsbdDeviceDescriptor *)ksceUsbdScanStaticDescriptor(device_id, 0, SCE_USBD_DESCRIPTOR_DEVICE);

  if (!(device->idVendor == 0x045c && (device->idProduct == 0x0134 || device->idProduct == 0x0134 )))
  {
    ksceDebugPrintf("Not supported!\n");
    return SCE_USBD_ATTACH_FAILED;
  }

  trace("scanning descriptors\n");

  {
    SceUsbdConfigurationDescriptor *cdesc;
    if ((cdesc = (SceUsbdConfigurationDescriptor *)ksceUsbdScanStaticDescriptor(device_id, NULL,
                                                                                SCE_USBD_DESCRIPTOR_CONFIGURATION))
        == NULL)
      return SCE_USBD_ATTACH_FAILED;



    SceUsbdEndpointDescriptor *endpoint;
    trace("scanning endpoints\n");
    endpoint
        = (SceUsbdEndpointDescriptor *)ksceUsbdScanStaticDescriptor(device_id, device, SCE_USBD_DESCRIPTOR_ENDPOINT);
    while (endpoint)
    {
      trace("got EP: %02x\n", endpoint->bEndpointAddress);
      if ((endpoint->bEndpointAddress & SCE_USBD_ENDPOINT_DIRECTION_BITS) == SCE_USBD_ENDPOINT_DIRECTION_IN && endpoint->bmAttributes == 2)
      {
        trace("opening in pipe\n");
        ctx.in_pipe_id = ksceUsbdOpenPipe(device_id, endpoint);
        trace("= 0x%08x\n", ctx.in_pipe_id);
      }
      else if ((endpoint->bEndpointAddress & SCE_USBD_ENDPOINT_DIRECTION_BITS) == SCE_USBD_ENDPOINT_DIRECTION_OUT)
      {
        trace("opening out pipe\n");
        ctx.out_pipe_id = ksceUsbdOpenPipe(device_id, endpoint);
        trace("= 0x%08x\n", ctx.out_pipe_id);
      }
      endpoint = (SceUsbdEndpointDescriptor *)ksceUsbdScanStaticDescriptor(device_id, endpoint,
                                                                           SCE_USBD_DESCRIPTOR_ENDPOINT);

      if (ctx.out_pipe_id > 0 && ctx.in_pipe_id > 0) break;

    }

    ctx.control_pipe_id = ksceUsbdOpenPipe(device_id, NULL);
    // set default config
    int r = ksceUsbdSetConfiguration(ctx.control_pipe_id, cdesc->bConfigurationValue, _callback_control, NULL);
#ifdef NDEBUG
    (void)r;
#endif
    trace("ksceUsbdSetConfiguration = 0x%08x\n", r);
    trace("waiting ef (cfg)\n");
    ksceKernelWaitEventFlag(transfer_ev, EVF_CTRL, SCE_EVENT_WAITCLEAR_PAT | SCE_EVENT_WAITAND, NULL, 0);

    if (ctx.out_pipe_id > 0 && ctx.in_pipe_id > 0 && ctx.control_pipe_id)
    {
      trace("doing identify\n");

      if (_identify() < 0) return SCE_USBD_ATTACH_FAILED;
      plugged = 1;
      return SCE_USBD_ATTACH_SUCCEEDED;
    }
  }
  return SCE_USBD_ATTACH_FAILED;
}

int libviral_detach(int device_id)
{
  ctx.in_pipe_id  = 0;
  ctx.out_pipe_id = 0;
  ctx.control_pipe_id = 0;
  plugged         = 0;
  return -1;
}




/*
 *  PUBLIC
 */

int libviral_start()
{
  uint32_t state;
  ENTER_SYSCALL(state);

  trace("starting VIRAL\n");
  if (started)
  {
    _error_return(-1, "Already started");
  }

  // reset ctx
  _init_ctx();

  started = 1;
  int ret = ksceUsbServMacSelect(2, 0);
#ifdef NDEBUG
  (void)ret;
#endif
  trace("MAC select = 0x%08x\n", ret);
  // TODO: enable ecchi

  ret = ksceUsbdRegisterDriver(&libviralDriver);
  trace("ksceUsbdRegisterDriver = 0x%08x\n", ret);
  EXIT_SYSCALL(state);
  if (ret < 0) return ret;
  return 0;
}

int libviral_stop()
{
  uint32_t state;
  ENTER_SYSCALL(state);
  if (!started)
  {
    _error_return(-1, "Not started");
  }

  started = 0;
  plugged = 0;
  if (ctx.in_pipe_id)
    ksceUsbdClosePipe(ctx.in_pipe_id);
  if (ctx.out_pipe_id)
    ksceUsbdClosePipe(ctx.out_pipe_id);
  if (ctx.control_pipe_id)
    ksceUsbdClosePipe(ctx.control_pipe_id);
  ksceUsbdUnregisterDriver(&libviralDriver);
  // TODO: disable ecchi
  ksceUsbServMacSelect(2, 1);

  ksceKernelSetEventFlag(transfer_ev, EVF_CTRL);
  ksceKernelSetEventFlag(transfer_ev, EVF_SEND);
  ksceKernelSetEventFlag(transfer_ev, EVF_RECV);

  EXIT_SYSCALL(state);

  return 1;
  // TODO: restore udcd?
}

int libviral_device_connected()
{
  return (started && plugged);
}

int _send_generic(uint32_t freq, irpulse_t* kpulses, int size)
{
  str_t compressed = str_make();
  compress_pulses(kpulses, size, &compressed);
  free(kpulses);

  str_t message = str_make();
  str_append_data(&message, c_transmit, sizeof c_transmit);
  freq += 0x7ffff;
  str_pack_u8(&message, mangle(freq >> 8));
  str_pack_u8(&message, mangle(freq >> 16));
  str_pack_u8(&message, mangle(freq));
  str_pack_u8(&message, mangle(compressed.len >> 8));
  str_pack_u8(&message, mangle(compressed.len));
  str_append_str(&message, &compressed);
  str_free(&compressed);

  size_t i = 0;
  uint8_t buffer[64];

  int result = 0;

  while (i != message.len) {
    size_t chunk = MIN(62, message.len - i);
    memcpy(buffer, message.str + i, chunk);
    i += chunk;
    if (chunk == 62) {
        buffer[chunk] = checksum(buffer, chunk);
        chunk++;
    }
    int len = 0;
    len = _send(buffer, chunk);
    if (len < 0)
    {
        result = len;
        break;
    }
//    wait_ms(2);
  }
  str_free(&message);
  return result;
}

void _dump_pulses(const irpulse_t* pulses, int size)
{
    trace("====================\n");
    for (int i =0; i<size; i++)
    {
        trace("{%u, %u}\n", pulses[i].on, pulses[i].off);
    }
    trace("====================\n");
}

int libviral_send_nec(const uint32_t code)
{
  uint32_t state;
  ENTER_SYSCALL(state);

  if (!started || !plugged)
    _error_return(-2, "USB device unavailable");

  trace("NEC code: 0x%08X\n", code);

  irpulse_t* kpulses = _encode_nec(code);
  _dump_pulses(kpulses, 34);
  int ret = _send_generic(38000, kpulses, 34);
  if (ret < 0 )
    _error_return(ret, "Error");

  EXIT_SYSCALL(state);

  return 0;
}

int libviral_send_pulses(uint32_t freq, const irpulse_t* pulses, int size)
{
  uint32_t state;
  ENTER_SYSCALL(state);

  if (!started || !plugged)
    _error_return(-2, "USB device unavailable");

  trace("size: %d\n", size);

  irpulse_t* kpulses = malloc(size*sizeof(irpulse_t));
  ksceKernelCopyFromUser(kpulses, pulses, size*sizeof(irpulse_t));

  int ret = _send_generic(freq, kpulses, size);
  if (ret < 0 )
    _error_return(ret, "Error");

  EXIT_SYSCALL(state);

  return 0;
}

int libviral_read_data(unsigned char *buf, int size)
{
  uint32_t state;
  int ret = 0;
//  unsigned char kbuf[64];
  ENTER_SYSCALL(state);

  // TODO

  EXIT_SYSCALL(state);
  return ret;

}


void _start() __attribute__((weak, alias("module_start")));

int module_start(SceSize args, void *argp)
{
  trace("VIRAL starting\n");
  initCompat();
  ksceKernelRegisterSysEventHandler("zlibviral_sysevent", libviral_sysevent_handler, NULL);
  transfer_ev = ksceKernelCreateEventFlag("libviral_transfer", 0, 0, NULL);
  trace("ef: 0x%08x\n", transfer_ev);
  return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, void *argp)
{
  libviral_stop();
  return SCE_KERNEL_STOP_SUCCESS;
}
