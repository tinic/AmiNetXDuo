/*
 * <exec/ports.h> for the src/common host tests: the fields compat.c sets on
 * its timer.device reply port, and nothing else.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef AMINETXDUO_COMMON_TEST_EXEC_PORTS_H
#define AMINETXDUO_COMMON_TEST_EXEC_PORTS_H

#include <exec/types.h>
#include <exec/nodes.h>
#include <exec/lists.h>
#include <exec/tasks.h>

struct Message
{
    struct Node     mn_Node;
    struct MsgPort *mn_ReplyPort;
    UWORD           mn_Length;
};

struct MsgPort
{
    struct Node  mp_Node;
    UBYTE        mp_Flags;
    UBYTE        mp_SigBit;
    struct Task *mp_SigTask;
    struct List  mp_MsgList;
};

#define NT_MSGPORT  4
#define NT_MESSAGE  5
#define PA_IGNORE   2

#endif
