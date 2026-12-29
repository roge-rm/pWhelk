/*
 * The call from the 68k side (palm/armlet.c) into the ARM blob
 * (arm/session.c) through PceNativeCall. The 68k side fills a pm_arm_call
 * in its own byte order (big-endian) and the ARM side reads it a byte at
 * a time, as the 68k only aligns it to 2 bytes. Pointers are passed as
 * they are: PACE's 68k addresses are the ARM's.
 */
#ifndef PM_ARM_H
#define PM_ARM_H

#define PM_ARM_ARGS 7

typedef struct pm_arm_call {
	unsigned long op;
	unsigned long a[PM_ARM_ARGS];
	/* 68k int fn(int what, unsigned long n, unsigned long total) for pm_prog, or 0. */
	unsigned long prog;
	/* 68k unsigned long fn(unsigned long cb, a1 to a6) for the PM_ARM_CB_* calls below. */
	unsigned long plat;
} pm_arm_call;

enum { RESET, POLL, KEY, DRAW, SSH, CLOSE };
enum { SEND=1, RECV, TIME_NOW, ALLOCATE, RELEASE };
#define PM_ARM_CB_ARGS 6
#define COLS 26
#define ROWS 11
#define PM_ARM_BAD        0xffffffffUL  /* an op the blob doesn't know, or globals not right */

/* The blob's resources, made by tools/palmblob.py. */
#define PM_ARM_HDR_TYPE   'armh'   /* id 0: the header below, big-endian */
#define PM_ARM_CODE_TYPE  'armc'   /* ids 1 to chunks: the image */
#define PM_ARM_REL_TYPE   'armr'   /* ids 1 to relchunks: offsets of words to add the base to */
#define PM_ARM_MAGIC      0x706d4131UL  /* "pmA1" */
#define PM_ARM_FLUSH_TYPE 'armf'   /* id 0: arm/cacheflush.s, run before the image's first call */

#endif
