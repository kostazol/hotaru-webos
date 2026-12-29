#include "chiaki/core_loader.h"

#include <assert.h>
#include <string.h>

int main(int argc, char **argv) {
    assert(argc == 4);
    config_host_t host = { .addr = "192.0.2.1",
                           .is_ps5 = true,
                           .server_mac = { 2 },
                           .psn_account_id = { 1 },
                           .rp_key = { 1 },
                           .rp_regist_key = { '1' } };
    assert(session_core_eligible(&host, NULL));
    host.is_ps5 = false;
    assert(session_core_eligible(&host, "core"));
    assert(!session_core_eligible(&host, "legacy"));
    host.via_psn = true;
    assert(session_core_eligible(&host, NULL)); /* LAN route of a console also known over PSN */
    host.addr[0] = 0;
    assert(!session_core_eligible(&host, NULL));
    host.addr[0] = '1';
    host.via_psn = false;
    host.server_mac[0] = 0;
    assert(!session_core_eligible(&host, NULL));
    host.server_mac[0] = 2;
    host.psn_account_id[0] = 0;
    assert(!session_core_eligible(&host, NULL));
    host.psn_account_id[0] = 1;
    host.rp_key[0] = 0;
    assert(!session_core_eligible(&host, NULL));
    host.rp_key[0] = 1;
    memcpy(host.addr, "ps.local", sizeof("ps.local"));
    assert(!session_core_eligible(&host, NULL));
    memset(host.addr, '1', sizeof(host.addr));
    assert(!session_core_eligible(&host, NULL));

    assert(!session_core_load(NULL));
    assert(!session_core_load("."));
    assert(!session_core_load("/dev/null"));
    assert(!session_core_load(argv[1])); /* wrong ABI */
    assert(!session_core_load(argv[2])); /* no sleep entry point */
    const session_core_api_t *api = session_core_load(argv[3]);
    assert(api && session_core_load(argv[3]) == api);
    assert(!api->start(NULL, NULL, NULL));
    api->pad(NULL, NULL);
    api->pin(NULL, NULL);
    assert(!api->sleep(NULL));
    api->stop(NULL);
    return 0;
}
