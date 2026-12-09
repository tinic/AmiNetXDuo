/*
 * <exec/io.h> for the src/common host tests: enough of a device and an I/O
 * request for the timer.device open in compat.c.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef AMINETXDUO_COMMON_TEST_EXEC_IO_H
#define AMINETXDUO_COMMON_TEST_EXEC_IO_H

#include <exec/types.h>
#include <exec/libraries.h>
#include <exec/ports.h>

struct Device
{
    struct Library dd_Library;
};

struct Unit
{
    struct MsgPort unit_MsgPort;
};

struct IORequest
{
    struct Message io_Message;
    struct Device *io_Device;
    struct Unit   *io_Unit;
    UWORD          io_Command;
    UBYTE          io_Flags;
    BYTE           io_Error;
};

#endif
