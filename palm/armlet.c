/*
 * Loads and calls the ARM blob (see armlet.h and tools/palmblob.py).
 * The image is copied whole into one non-movable chunk, which may be
 * over 64 KB, and every word listed in the 'armr' resources gets the
 * chunk's address added (little-endian, as the ARM reads it). Then the
 * 'armf' resource cleans the D-cache over it and invalidates the
 * I-cache. The blob's pm_plat calls come back to plat_cb here.
 */
#ifdef PM_ARM

#include <PalmOS.h>
#include "armlet.h"


/* Palm OS 5 calls not in the 4.0 SDK. */
typedef UInt32 NativeFuncType(const void *emul, void *userData, void *call68k);
UInt32 PceNativeCall(NativeFuncType *fn, void *userData) SYS_TRAP(0xA45A);
#define processorARMIfNotZero      0x00F00000UL

static UInt8 *blob;      /* the image, 8-byte aligned inside raw */
static MemPtr raw;
static NativeFuncType *entry;
static UInt32 image, bss, nrel, flushed;
static UInt16 pieces;

Boolean
armlet_have(void)
{
	UInt32 rom = 0, cpu = 0;

	FtrGet(sysFtrCreator, sysFtrNumROMVersion, &rom);
	if (rom < sysMakeROMVersion(5, 0, 0, sysROMStageRelease, 0)) {
		return false;
	}
	FtrGet(sysFtrCreator, sysFtrNumProcessorID, &cpu);
	return (cpu & processorARMIfNotZero) != 0;
}

static UInt32
be32(const UInt8 *p)
{
	return ((UInt32)p[0] << 24) | ((UInt32)p[1] << 16) | ((UInt32)p[2] << 8) | p[3];
}

/* The resource's bytes copied to dst; its size, or 0 if it's missing. */
static UInt32
copy_res(DmResType type, UInt16 id, UInt8 *dst, UInt32 room)
{
	MemHandle h;
	UInt32 n;

	h = DmGetResource(type, id);
	if (h == NULL) {
		return 0;
	}
	n = MemHandleSize(h);
	if (n > room) {
		n = 0;
	} else {
		MemMove(dst, MemHandleLock(h), (Int32)n);
		MemHandleUnlock(h);
	}
	DmReleaseResource(h);
	return n;
}

static Err
relocate(UInt16 nrp)
{
	MemHandle h;
	const UInt8 *r;
	UInt8 *w;
	UInt32 n, i, off, v, base, done;
	UInt16 id;

	base = (UInt32)blob;
	done = 0;
	for (id = 1; id <= nrp; id ++) {
		h = DmGetResource(PM_ARM_REL_TYPE, id);
		if (h == NULL) {
			return dmErrResourceNotFound;
		}
		r = (const UInt8 *)MemHandleLock(h);
		n = MemHandleSize(h) / 4;
		for (i = 0; i < n; i ++) {
			off = be32(r + 4 * i);
			if (off > image - 4) {
				break;
			}
			w = blob + off;
			v = (UInt32)w[0] | ((UInt32)w[1] << 8) | ((UInt32)w[2] << 16) | ((UInt32)w[3] << 24);
			v += base;
			w[0] = (UInt8)v;
			w[1] = (UInt8)(v >> 8);
			w[2] = (UInt8)(v >> 16);
			w[3] = (UInt8)(v >> 24);
		}
		MemHandleUnlock(h);
		DmReleaseResource(h);
		if (i < n) {
			return dmErrCorruptDatabase;
		}
		done += n;
	}
	return done == nrel ? 0 : dmErrCorruptDatabase;
}

/*
 * Runs 'armf' (arm/cacheflush.s) over the image, straight from its
 * resource as Palm OS runs armlets. 1 if the caches were done, 0 if the
 * CPU was in user mode, 2 if 'armf' is missing or not 8-byte aligned.
 */
static UInt32
flush(void)
{
	MemHandle h;
	MemPtr p;
	UInt32 range[2], r;

	h = DmGetResource(PM_ARM_FLUSH_TYPE, 0);
	if (h == NULL) {
		return 2;
	}
	p = MemHandleLock(h);
	range[0] = (UInt32)blob;
	range[1] = image;
	r = ((UInt32)p & 3) != 0 ? 2 : PceNativeCall((NativeFuncType *)p, range);
	MemHandleUnlock(h);
	DmReleaseResource(h);
	return r;
}

Err
armlet_load(void)
{
	UInt8 hdr[28];
	UInt32 off, n, entry_off;
	UInt16 id, nrp;
	Err err;

	if (raw != NULL) {
		return 0;
	}
	if (!armlet_have()) {
		return sysErrNotAllowed;
	}
	if (copy_res(PM_ARM_HDR_TYPE, 0, hdr, sizeof hdr) != sizeof hdr
		|| be32(hdr) != PM_ARM_MAGIC) {
		return dmErrResourceNotFound;
	}
	image = be32(hdr + 4);
	bss = be32(hdr + 8);
	entry_off = be32(hdr + 12);
	pieces = (UInt16)be32(hdr + 16);
	nrel = be32(hdr + 20);
	nrp = (UInt16)be32(hdr + 24);
	if (image < 4 || entry_off > image - 4 || image > 0x7ffffff8UL || bss > 0x7ffffff8UL - image || pieces == 65535 || nrp == 65535) {
		return dmErrCorruptDatabase;
	}
	/* Owner 0, as OS 5 stops on MemPtrOwner. The chunk outlives the app,
	   so armlet_free must run before it exits. */
	raw = MemChunkNew(0, image + bss + 7,
		memNewChunkFlagNonMovable | memNewChunkFlagAllowLarge);
	if (raw == NULL) {
		return memErrNotEnoughSpace;
	}
	blob = (UInt8 *)(((UInt32)raw + 7) & ~7UL);
	off = 0;
	for (id = 1; id <= pieces; id ++) {
		n = copy_res(PM_ARM_CODE_TYPE, id, blob + off, image - off);
		if (n == 0) {
			break;
		}
		off += n;
	}
	err = off == image ? relocate(nrp) : dmErrResourceNotFound;
	if (err != 0) {
		armlet_free();
		return err;
	}
	if (bss > 0) {
		MemSet(blob + image, (Int32)bss, 0);
	}
	flushed = flush();
	entry = (NativeFuncType *)(blob + entry_off);
	return 0;
}

void
armlet_free(void)
{
	if (raw != NULL) {
		/* The blob's stack and arena are in this chunk. */
		MemSet(raw, (Int32)(image + bss + 7), 0);
		MemPtrFree(raw);
		raw = NULL;
		blob = NULL;
		entry = NULL;
	}
}

UInt32 armlet_image(void) { return image; }
UInt32 armlet_bss(void) { return bss; }
UInt32 armlet_relocs(void) { return nrel; }
UInt16 armlet_pieces(void) { return pieces; }
UInt32 armlet_flushed(void) { return flushed; }
UInt32 armlet_base(void) { return (UInt32)blob; }

extern UInt32 plat_cb(UInt32, UInt32, UInt32, UInt32, UInt32, UInt32, UInt32);
UInt32
armlet_call(UInt32 op, const UInt32 *args, UInt16 nargs,
	int (*prog)(int what, unsigned long n, unsigned long total))
{
	pm_arm_call c;
	UInt16 i;

	if (entry == NULL) {
		return PM_ARM_BAD;
	}
	MemSet(&c, sizeof c, 0);
	c.op = op;
	for (i = 0; i < nargs && i < PM_ARM_ARGS; i ++) {
		c.a[i] = args[i];
	}
	c.prog = (UInt32)prog;
	c.plat = (UInt32)plat_cb;
	return PceNativeCall(entry, &c);
}

#endif
