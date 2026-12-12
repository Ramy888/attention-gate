/* ability_id.c: print the id of each custom ability name given (codelab step 8).
 * Build: qcc -Vgcc_ntox86_64 -o ability_id ability_id.c
 * Run as a normal user, not root or sudo: a caller holding able_create would create missing abilities. */
#include <stdio.h>
#include <string.h>
#include <sys/procmgr.h>

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        int id = procmgr_ability_lookup(argv[i]);
        if (id < 0)
            printf("%s: error %s\n", argv[i], strerror(-id));
        else if (id & PROCMGR_AID_UNCREATED)
            printf("%s: not created yet (temporary id %d)\n", argv[i], id);
        else
            printf("%s = %d\n", argv[i], id);
    }
    return 0;
}
