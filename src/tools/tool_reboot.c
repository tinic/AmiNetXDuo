/*
 * tool_reboot, flush every volume and restart: see tool_reboot.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "tool_reboot.h"

#include <dos/dosextens.h>

/* The ports are collected under the DosList lock and the packets sent with it
   given back: DoPkt() waits, and the handler can want the DosList to answer. */
#define TOOL_FLUSH_MAX  16

LONG tool_reboot_flush(char *failed, ULONG cap)
{
    /* Static: a Shell command has 4 KB of stack, and this is 600 bytes. */
    static struct MsgPort *ports[TOOL_FLUSH_MAX];
    static char            names[TOOL_FLUSH_MAX][32];
    struct DosList        *dl;
    ULONG                  n = 0;
    ULONG                  i;
    LONG                   result;

    dl = LockDosList(LDF_VOLUMES | LDF_READ);
    if (dl != NULL)
    {
        while (n < (ULONG)TOOL_FLUSH_MAX &&
               (dl = NextDosEntry(dl, LDF_VOLUMES | LDF_READ)) != NULL)
        {
            if (dl->dol_Task != NULL)
            {
                const UBYTE *b = (const UBYTE *)BADDR(dl->dol_Name);
                ULONG        k = 0;

                if (b != NULL)
                    for (; k < (ULONG)b[0] && k + 1UL < sizeof(names[0]); k++)
                        names[n][k] = (char)b[1 + k];
                names[n][k] = '\0';
                ports[n++] = dl->dol_Task;
            }
        }
        UnLockDosList(LDF_VOLUMES | LDF_READ);
    }

    result = (LONG)n;
    for (i = 0; i < n; i++)
    {
        /* A handler with nothing to write out may not know the packet; that
           is not a failure to write. */
        if (!DoPkt(ports[i], ACTION_FLUSH, 0, 0, 0, 0, 0) &&
            IoErr() != ERROR_ACTION_NOT_KNOWN && result >= 0L)
        {
            result = -1L;
            if (failed != NULL && cap > 0UL)
                tool_copy_string(failed, cap, names[i]);
        }
    }

    return result;
}

VOID tool_reboot(VOID)
{
    (VOID)tool_reboot_flush(NULL, 0);

    /* Half a second for what is still leaving: httpd's close frame and FIN,
       so the console viewer is told it is a reboot, not a dropped link. */
    Delay(25);

    ColdReboot();
}
