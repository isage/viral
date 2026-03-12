#include <psp2/kernel/clib.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <viral.h>

int main(int argc, char *argv[])
{
    unsigned char buf;
    libviral_start();

    sceClibPrintf("waiting for device\n");
    while(!libviral_device_connected())
    {
        sceKernelDelayThread(1000);
    }

    sceClibPrintf("device found\n");
    int f = libviral_send_nec(0x00fea857);
    if (f < 0)
    {
        sceClibPrintf("unable to send\n");
        exit(-1);
    }

    sceKernelDelayThread(5000000);

    libviral_stop();

    return 0;
}
