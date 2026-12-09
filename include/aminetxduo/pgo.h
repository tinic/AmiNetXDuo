/*
 * aminetxduo/pgo.h -- the one call a profiled image makes.
 *
 * AMI_PGO_DUMP() writes the image's profile in an AMINETXDUO_PGO=GENERATE
 * build (src/common/ami_pgo_dump.c).  In a USE build it calls the same
 * function, which is empty there: the call has to be in both, or the calling
 * function has one flow graph while it is profiled and another while the
 * profile is applied, and gcc drops its counts.  Without PGO it is nothing.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AMINETXDUO_PGO_H
#define AMINETXDUO_PGO_H

#if defined(AMINETXDUO_PGO_GENERATE) || defined(AMINETXDUO_PGO_USE)
void ami_pgo_dump(void);
#define AMI_PGO_DUMP() ami_pgo_dump()
#else
#define AMI_PGO_DUMP() ((void)0)
#endif

#endif /* AMINETXDUO_PGO_H */
