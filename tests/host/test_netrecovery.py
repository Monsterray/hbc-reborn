"""Exercise cleanup supervision independently of the wedged worker mutex."""
import pathlib
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "lib"))
import hostcc  # noqa: E402


@hostcc.requires_cc
class NetrecoveryTest(unittest.TestCase):
    def test_restart_escalation(self):
        tmp = hostcc.sources("netrecovery", {
            "ogc/machine/processor.h": "#pragma once\n#include <stdint.h>\n"
                                       "typedef uint32_t u32; typedef uint64_t u64;\n"
                                       "#define _CPU_ISR_Disable(x) ((x)=0)\n"
                                       "#define _CPU_ISR_Restore(x) ((void)(x))\n",
            "ogc/lwp_watchdog.h": "#include <ogc/machine/processor.h>\nextern u64 now;\n"
                                  "static inline u64 gettime(void) { return now; }\n"
                                  "#define ticks_to_millisecs(t) (t)\n",
            "check.c": r'''
#include <assert.h>
#include <stdint.h>
#include "netrecovery.h"
uint64_t now;
int main(void) {
    netrecovery_reset();
    netrecovery_cleanup_begin(); // zero is a valid start time
    now = 100000;
    assert(!netrecovery_take_hang()); // unrelated cleanup does not request recovery
    netrecovery_request();
    assert(netrecovery_take_hang()); // Restart during existing stuck cleanup
    assert(!netrecovery_take_hang()); // consume only once
    netrecovery_reset();
    now = 200000;
    netrecovery_request();
    netrecovery_cleanup_begin();
    now += HBC_NET_CLEANUP_TIMEOUT_MS - 1;
    assert(!netrecovery_take_hang());
    now++;
    assert(netrecovery_take_hang()); // Restart led to stuck cleanup
    assert(!netrecovery_take_hang());
    netrecovery_reset();
    netrecovery_request();
    netrecovery_cleanup_begin();
    netrecovery_cleanup_complete();
    now += 100000;
    assert(!netrecovery_take_hang()); // cleanup finished normally
    netrecovery_cleanup_begin();
    now += HBC_NET_CLEANUP_TIMEOUT_MS;
    netrecovery_ready();
    assert(!netrecovery_take_hang()); // old requests cannot affect later work

    // The listener coming up while a Restart is asked for keeps its request.
    {
        volatile bool restart = true;
        netrecovery_reset();
        netrecovery_request();
        netrecovery_ready_unless(&restart);
        netrecovery_cleanup_begin();
        now += HBC_NET_CLEANUP_TIMEOUT_MS;
        assert(netrecovery_take_hang());
        restart = false;
        netrecovery_reset();
        netrecovery_request();
        netrecovery_ready_unless(&restart);
        netrecovery_cleanup_begin();
        now += HBC_NET_CLEANUP_TIMEOUT_MS;
        assert(!netrecovery_take_hang());
    }
    netrecovery_request();
    netrecovery_reset();
    assert(!netrecovery_take_hang()); // new boot has no pending request
    // Automatic fault recovery uses the same supervisor without any user input.
    netrecovery_reset();
    netrecovery_request(); // failure arms supervision before entering cleanup
    netrecovery_cleanup_begin();
    now += HBC_NET_CLEANUP_TIMEOUT_MS;
    assert(netrecovery_take_hang());
    netrecovery_reset();
    // A failed start whose cleanup returns is left to the menu's own retry
    // backoff: no channel reload, however long the network stays down.
    netrecovery_request();
    netrecovery_cleanup_begin();
    netrecovery_cleanup_complete();
    now += 10 * HBC_NET_CLEANUP_TIMEOUT_MS;
    assert(!netrecovery_take_hang());
    // After a cancelled start the cleanup may wait out a slow IOS step: the
    // 5 s timeout must not fire, the start's 30 s one does.
    netrecovery_reset();
    netrecovery_request();
    netrecovery_cleanup_begin_after_start();
    now += HBC_NET_CLEANUP_TIMEOUT_MS;
    assert(!netrecovery_take_hang());
    now += HBC_NET_CLEANUP_AFTER_START_TIMEOUT_MS - HBC_NET_CLEANUP_TIMEOUT_MS - 1;
    assert(!netrecovery_take_hang());
    now++;
    assert(netrecovery_take_hang());
    // and the next ordinary cleanup is back to 5 s
    netrecovery_reset();
    netrecovery_request();
    netrecovery_cleanup_begin();
    now += HBC_NET_CLEANUP_TIMEOUT_MS;
    assert(netrecovery_take_hang());
    return 0;
}
'''})
        exe = hostcc.build("netrecovery", ["-std=c99", "-Wall", "-Wextra", "-Werror",
                                           "-I", tmp, "-I", ROOT / "channel/channelapp/source",
                                           tmp / "check.c", ROOT / "channel/channelapp/source/netrecovery.c"])
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
