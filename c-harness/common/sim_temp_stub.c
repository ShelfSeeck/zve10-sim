#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(__arm__)
__asm__(".symver dlsym, dlsym@GLIBC_2.4");
#endif

int osal_snd_sync_msg(unsigned int msg_id, void *msg)
{
    static int (*real_fn)(unsigned int, void *) = NULL;
    if (!real_fn) {
        real_fn = (int (*)(unsigned int, void *))dlsym(RTLD_NEXT, "osal_snd_sync_msg");
    }
    if (msg_id == 0x92026fu && msg) {
        uint8_t *b = (uint8_t *)msg;
        unsigned char cmd = b[0x1a];
        int raw_box = 650;
        int deg_f = 95;
        FILE *fp = fopen("/tmp/sim_temp", "r");
        if (fp) {
            (void)fscanf(fp, "%d %d", &raw_box, &deg_f);
            fclose(fp);
        }
        if (cmd == 28u) {
            b[0x10] = (uint8_t)(raw_box & 0xFF);
            b[0x11] = (uint8_t)((raw_box >> 8) & 0xFF);
            return 0;
        }
        if (cmd == 1u) {
            b[0x10] = (uint8_t)(deg_f & 0xFF);
            return 0;
        }
    }
    return real_fn ? real_fn(msg_id, msg) : -1;
}
