#include "core_loader.h"

#ifdef HOTARU_HAVE_CORE
#include <arpa/inet.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

bool session_core_eligible(const config_host_t *host, const char *backend) {
    /* A paired LAN entry can also have via_psn set. The app clears its address
     * when it chooses the PSN route. Leave names and incomplete pairings to libchiaki. */
    if (backend && *backend && strcmp(backend, "core") != 0) return false;
    static const uint8_t zero[16] = { 0 };
    struct in_addr addr;
    return memchr(host->addr, 0, sizeof(host->addr)) && inet_pton(AF_INET, host->addr, &addr) == 1 &&
           memcmp(host->server_mac, zero, sizeof(host->server_mac)) != 0 &&
           memcmp(host->psn_account_id, zero, sizeof(host->psn_account_id)) != 0 &&
           memcmp(host->rp_regist_key, zero, sizeof(host->rp_regist_key)) != 0 &&
           memcmp(host->rp_key, zero, sizeof(host->rp_key)) != 0;
}

const session_core_api_t *session_core_load(const char *base_dir) {
    static session_core_api_t api;
    if (api.start) return &api;
    /* Only the copy installed next to this executable. Never search the working directory. */
    if (!base_dir || base_dir[0] != '/') return NULL;
    char path[4096];
    int len = snprintf(path, sizeof(path), "%s/libhotaru-core.so", base_dir);
    if (len < 0 || (size_t)len >= sizeof(path)) return NULL;
    void *lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!lib) return NULL;
    __typeof__(&session_core_abi) abi = dlsym(lib, "session_core_abi");
    session_core_api_t candidate = {
        .start = dlsym(lib, "session_core_start"),
        .stop = dlsym(lib, "session_core_stop"),
        .pad = dlsym(lib, "session_core_pad"),
        .pin = dlsym(lib, "session_core_pin"),
        .sleep = dlsym(lib, "session_core_sleep"),
    };
    if (!abi || abi() != HOTARU_CORE_ABI || !candidate.start || !candidate.stop || !candidate.pad || !candidate.pin ||
        !candidate.sleep) {
        dlclose(lib);
        return NULL;
    }
    api = candidate;
    return &api;
}
#endif
