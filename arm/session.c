/* PACE bridge adapted from pMail. */
#include "pm_arm.h"
#include "terminal.h"
#include "telnet.h"
#include "ssh/api.h"
#define STACK_LEN  32768UL
static unsigned long stack[STACK_LEN / 4] __attribute__((aligned(8)));

unsigned long pm_arm_on_stack(unsigned long (*fn)(void *), void *arg, void *top);

typedef unsigned long call68k_fn(const void *emul, unsigned long fn,
	const void *args, unsigned long size);

/* Set for the length of one call. */
static const void *emul;
static call68k_fn *call68k;
static unsigned long plat68k;

static unsigned long
rd32(const unsigned char *p)
{
	return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16)
		| ((unsigned long)p[2] << 8) | p[3];
}

static void
wr32(unsigned char *p, unsigned long v)
{
	p[0] = (unsigned char)(v >> 24);
	p[1] = (unsigned char)(v >> 16);
	p[2] = (unsigned char)(v >> 8);
	p[3] = (unsigned char)v;
}

unsigned long
pm_arm_68k(unsigned long cb, unsigned long a1, unsigned long a2,
	unsigned long a3, unsigned long a4, unsigned long a5, unsigned long a6)
{
	unsigned char args[4 * (1 + PM_ARM_CB_ARGS)];

	wr32(args, cb);
	wr32(args + 4, a1);
	wr32(args + 8, a2);
	wr32(args + 12, a3);
	wr32(args + 16, a4);
	wr32(args + 20, a5);
	wr32(args + 24, a6);
	return call68k(emul, plat68k, args, sizeof args);
}

int pw_send(const void *p, int n) { return pm_arm_68k(SEND,(unsigned long)p,n,0,0,0,0); }
int pw_recv(void *p, int n) { return pm_arm_68k(RECV,(unsigned long)p,n,0,0,0,0); }
unsigned long pw_time(void) { return pm_arm_68k(TIME_NOW,0,0,0,0,0,0); }
void *pw_alloc(unsigned long n) { return (void *)pm_arm_68k(ALLOCATE,n,0,0,0,0,0); }
void pw_free(void *p) { if (p) pm_arm_68k(RELEASE,(unsigned long)p,0,0,0,0,0); }

static Terminal term;
static Telnet tel;
static unsigned char out[2048], in[1024];
static int mode, first, end, overflow, pending;

static int queue(void *ctx, const unsigned char *p, int n)
{
	if (n > (int)sizeof out - end) {
		overflow = 1;
		return 0;
	}
	while (n--) out[end++] = *p++;
	return 1;
}

static void reply(void *ctx, const unsigned char *p, int n)
{
	unsigned char tmp[64];
	if (mode == 1) {
		n = telnet_encode(tmp, sizeof tmp, p, n);
		if (n < 0) { overflow = 1; return; }
		p = tmp;
	}
	queue(ctx,p,n);
}

static int poll_session(void)
{
	int n;
	if (overflow) return -1;
	if (first < end) {
		if (!pending) pending = end - first;
		if (!mode) n = pw_ssh(PW_WRITE,out + first,pending,0,0);
		else
		n = pw_send(out + first,pending);
		if (n < 0) return -1;
		if (n) {
			pending = 0;
			first += n;
			if (first == end) first = end = 0;
		}
	}
	if (!mode) n = pw_ssh(PW_READ,in,sizeof in,0,0);
	else
	n = pw_recv(in,sizeof in);
	if (n > 0 && mode == 1) n = telnet_receive(&tel,in,n,queue,0);
	if (n > 0) term_feed(&term,in,n,reply,0);
	return n;
}

static unsigned long run(void *data)
{
	unsigned long *a = data;
	unsigned char *p = (void *)a[1], key[12];
	int i, j, n;
	TermScreen *page = term.alt ? &term.alternate : &term.normal;
	switch (a[0]) {
	case RESET:
		mode = a[1];
		term_reset(&term,COLS,ROWS);
		first = end = overflow = pending = 0;
		telnet_reset(&tel);
		telnet_size(&tel,COLS,ROWS,queue,0);
		return 1;
	case KEY:
		if (a[1] >= 256) n = term_key(&term,a[1]-256,key);
		else { key[0] = a[1]; n = 1; }
		reply(0,key,n);
		if (mode == 1 && !telnet_remote_echo(&tel)) term_feed(&term,key,n,reply,0);
		return 1;
	case POLL:
		return poll_session();
	case DRAW:
		for (i=0; i<ROWS; ++i) {
			const TermCell *line = term_line(&term,i,0);
			for (j=0; j<COLS; ++j) {
				unsigned g = line[j].glyph;
				*p++ = g >= 32 && g <= 255 ? g : (g >= 0x2500 && g <= 0x257f ? '+' : '?');
			}
		}
		*p++ = term.cursor ? page->row : 255;
		*p = page->col < COLS ? page->col : COLS-1;
		return 1;
	case SSH:
		return pw_ssh(a[1],(void *)a[2],a[3],(const char *)a[4],(const char *)a[5]);
	case CLOSE:
		return pw_ssh(PW_CLOSE,0,0,0,0);
	}
	return PM_ARM_BAD;
}

unsigned long pm_arm_entry(const void *e, void *ud, call68k_fn *cb)
	__attribute__((section(".text.entry")));

unsigned long pm_arm_entry(const void *e, void *ud, call68k_fn *cb)
{
	unsigned long a[PM_ARM_ARGS+1];
	unsigned char *c = ud;
	int i;
	emul = e;
	call68k = cb;
	plat68k = rd32(c + 8 + 4 * PM_ARM_ARGS);
	for (i=0; i<=PM_ARM_ARGS; ++i) a[i]=rd32(c+4*i);
	return pm_arm_on_stack(run,a,stack+STACK_LEN/4);
}
