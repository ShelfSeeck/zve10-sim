/* AArch64 Gen2 BIONZ XR LD_PRELOAD preservation wrapper.
 * Ensures the simulator preload library and user plugins under /usr/lib/sim-plugins/
 * survive child process launches even when firmware calls setenv()/putenv("LD_PRELOAD=...").
 * Host-testable under #ifdef SIM_GEN2_PRELOAD_HOST_TEST.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#ifndef SIM_GEN2_PRELOAD_SELF
#define SIM_GEN2_PRELOAD_SELF "/usr/lib/libsim-gen2-preload.so"
#endif

#ifndef SIM_GEN2_PLUGINS_PFX
#define SIM_GEN2_PLUGINS_PFX  "/usr/lib/sim-plugins/"
#endif

static char sim_gen2_init_plugins[1024];
static int sim_gen2_init_plugins_captured = 0;

static int sim_gen2_preload_has_token(const char *list, const char *tok, size_t tok_len)
{
    if (!list || !*list || !tok_len) return 0;
    const char *p = list;
    while (*p) {
        const char *sep = strchr(p, ':');
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        if (len == tok_len && memcmp(p, tok, tok_len) == 0) return 1;
        if (!sep) break;
        p = sep + 1;
    }
    return 0;
}

static int sim_gen2_preload_append_token(char *out, size_t cap, size_t *out_len,
                                         const char *tok, size_t tok_len)
{
    if (!tok || !tok_len) return 0;
    if (sim_gen2_preload_has_token(out, tok, tok_len)) return 0;
    size_t need = (*out_len > 0 ? 1u : 0u) + tok_len;
    if (*out_len + need >= cap) return -1;
    if (*out_len > 0) out[(*out_len)++] = ':';
    memcpy(out + *out_len, tok, tok_len);
    *out_len += tok_len;
    out[*out_len] = '\0';
    return 0;
}

static void sim_gen2_capture_plugins_from_str(const char *cur)
{
    sim_gen2_init_plugins_captured = 1;
    sim_gen2_init_plugins[0] = '\0';
    if (!cur || !*cur) return;
    size_t out_len = 0;
    const size_t pfx_len = sizeof(SIM_GEN2_PLUGINS_PFX) - 1u;
    const char *p = cur;
    while (*p) {
        const char *sep = strchr(p, ':');
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        if (len > pfx_len && memcmp(p, SIM_GEN2_PLUGINS_PFX, pfx_len) == 0) {
            (void)sim_gen2_preload_append_token(
                sim_gen2_init_plugins, sizeof sim_gen2_init_plugins, &out_len, p, len);
        }
        if (!sep) break;
        p = sep + 1;
    }
}

static int sim_gen2_build_wrapped_preload_locked(const char *val, char *out, size_t cap)
{
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    size_t out_len = 0;
    if (!sim_gen2_init_plugins_captured) {
        sim_gen2_capture_plugins_from_str(getenv("LD_PRELOAD"));
    }

    if (sim_gen2_preload_append_token(
            out, cap, &out_len, SIM_GEN2_PRELOAD_SELF, sizeof(SIM_GEN2_PRELOAD_SELF) - 1u) < 0)
        return -1;

    if (val && *val) {
        const char *p = val;
        while (*p) {
            const char *sep = strchr(p, ':');
            size_t len = sep ? (size_t)(sep - p) : strlen(p);
            if (len > 0 && sim_gen2_preload_append_token(out, cap, &out_len, p, len) < 0)
                return -1;
            if (!sep) break;
            p = sep + 1;
        }
    }

    if (sim_gen2_init_plugins[0]) {
        const char *p = sim_gen2_init_plugins;
        while (*p) {
            const char *sep = strchr(p, ':');
            size_t len = sep ? (size_t)(sep - p) : strlen(p);
            if (len > 0 && sim_gen2_preload_append_token(out, cap, &out_len, p, len) < 0)
                return -1;
            if (!sep) break;
            p = sep + 1;
        }
    }
    return 0;
}

#ifndef SIM_GEN2_PRELOAD_HOST_TEST
static pthread_mutex_t sim_gen2_env_mtx = PTHREAD_MUTEX_INITIALIZER;

static int (*sim_gen2_get_real_setenv(void))(const char *, const char *, int)
{
    static int (*real_setenv)(const char *, const char *, int) = NULL;
    if (!real_setenv) {
        real_setenv = (int (*)(const char *, const char *, int))dlsym(RTLD_NEXT, "setenv");
    }
    return real_setenv;
}

static int sim_gen2_apply_wrapped_preload(const char *value, int overwrite)
{
    int (*real_setenv)(const char *, const char *, int) = sim_gen2_get_real_setenv();
    if (!real_setenv) { errno = ENOSYS; return -1; }
    pthread_mutex_lock(&sim_gen2_env_mtx);
    if (!overwrite && getenv("LD_PRELOAD") != NULL) {
        pthread_mutex_unlock(&sim_gen2_env_mtx);
        return 0;
    }
    char wrapped[2048];
    if (sim_gen2_build_wrapped_preload_locked(value, wrapped, sizeof wrapped) < 0) {
        pthread_mutex_unlock(&sim_gen2_env_mtx);
        errno = ENAMETOOLONG;
        return -1;
    }
    int rc = real_setenv("LD_PRELOAD", wrapped, overwrite);
    pthread_mutex_unlock(&sim_gen2_env_mtx);
    return rc;
}

int setenv(const char *name, const char *value, int overwrite)
{
    if (name && strcmp(name, "LD_PRELOAD") == 0) {
        return sim_gen2_apply_wrapped_preload(value, overwrite);
    }
    int (*real_setenv)(const char *, const char *, int) = sim_gen2_get_real_setenv();
    if (!real_setenv) { errno = ENOSYS; return -1; }
    return real_setenv(name, value, overwrite);
}

int putenv(char *string)
{
    static int (*real_putenv)(char *) = NULL;
    if (!real_putenv) real_putenv = (int (*)(char *))dlsym(RTLD_NEXT, "putenv");
    if (!real_putenv) { errno = ENOSYS; return -1; }
    char * volatile vstr = string;
    if (vstr && strncmp(vstr, "LD_PRELOAD=", 11) == 0) {
        return sim_gen2_apply_wrapped_preload(vstr + 11, 1);
    }
    return real_putenv(string);
}

__attribute__((constructor)) static void sim_gen2_preload_init(void)
{
    pthread_mutex_lock(&sim_gen2_env_mtx);
    sim_gen2_capture_plugins_from_str(getenv("LD_PRELOAD"));
    pthread_mutex_unlock(&sim_gen2_env_mtx);
}
#endif
