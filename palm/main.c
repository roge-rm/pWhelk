#include <PalmOS.h>
#include <NetMgr.h>
#include "armlet.h"

#define TIMEOUT (SysTicksPerSecond()*15L)
static FormPtr form;
static UInt16 ref, mode;
static Boolean opened, active, control;
static NetSocketRef sock = -1;
static NetHostInfoBufType dns;
static Char pass[96], user[64], host[128], port[6];
static UInt8 display[ROWS*COLS+2];
enum { HOME, HANDSHAKE, PASSWORD, LOGIN, SHELL };
static UInt16 state;
static UInt32 started;

UInt32 plat_cb(UInt32 op, UInt32 a, UInt32 b, UInt32 c, UInt32 d, UInt32 e, UInt32 f)
{
	Err err = 0;
	Int16 n;
	UInt32 base, p;
	switch (op) {
	case SEND:
	case RECV:
		if (b > 8192) b = 8192;
		if (op == SEND)
			n = NetLibSend(ref,sock,(void *)a,b,0,NULL,0,1,&err);
		else
			n = NetLibReceive(ref,sock,(void *)a,b,0,NULL,NULL,1,&err);
		if (n > 0) return n;
		if (err == netErrTimeout || err == netErrWouldBlock) return 0;
		return -1;
	case TIME_NOW:
		return TimGetSeconds()-2082844800UL;
	case ALLOCATE:
		if (a > 0x100000UL) return 0;
		/* The SSH session holds two packet buffers and exceeds 64 KB. */
		base = (UInt32)MemChunkNew(0,a+12,memNewChunkFlagNonMovable | memNewChunkFlagAllowLarge);
		if (!base) return 0;
		p = (base+11) & ~7UL;
		*((UInt32 *)p-1) = base;
		return p;
	case RELEASE:
		MemPtrFree((void *)*((UInt32 *)a-1));
	}
	return 0;
}

static Int32 call(UInt32 op, UInt32 value)
{
	return armlet_call(op,&value,1,NULL);
}

static Int32 ssh(UInt32 op, void *buf, UInt32 len)
{
	UInt32 args[5];
	args[0]=op; args[1]=(UInt32)buf; args[2]=len;
	args[3]=(UInt32)user; args[4]=(UInt32)pass;
	return armlet_call(SSH,args,5,NULL);
}

/* Replace the private seed before sending the first handshake packet. */
static Boolean seed(void)
{
	UInt8 data[32];
	LocalID id = DmFindDatabase(0,"pWhelk Seed");
	DmOpenRef db;
	UInt32 type, creator;
	MemHandle h;
	Boolean ok = false;
	if (!id || DmDatabaseInfo(0,id,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,&type,&creator)
		|| type!='Seed' || creator!='PWlk') return false;
	db = DmOpenDatabase(0,id,dmModeReadWrite);
	if (!db) return false;
	h = DmGetRecord(db,0);
	if (h) {
		if (MemHandleSize(h) == sizeof data) {
			void *p = MemHandleLock(h);
			MemMove(data,p,sizeof data);
			ok = ssh(0,data,sizeof data)==1 && !DmWrite(p,0,data,sizeof data);
			MemSet(data,sizeof data,0);
			MemHandleUnlock(h);
		}
		if (DmReleaseRecord(db,0,ok)) ok=false;
	}
	if (DmCloseDatabase(db)) ok=false;
	return ok;
}

static void *object(UInt16 id)
{
	return FrmGetObjectPtr(form,FrmGetObjectIndex(form,id));
}

static void field(UInt16 id, Char *s)
{
	FieldPtr f = object(id);
	FldSetSelection(f,0,FldGetTextLength(f));
	FldInsert(f,s,StrLen(s));
}

static Char *text(UInt16 id)
{
	Char *s = FldGetTextPtr(object(id));
	return s ? s : "";
}

static void show(UInt16 id)
{
	if (form) {
		FrmEraseForm(form);
		FrmDeleteForm(form);
	}
	form = FrmInitForm(id);
	FrmSetActiveForm(form);
	FrmDrawForm(form);
	if (id==100) {
		CtlSetValue(object(10+mode),1);
		field(20,host);
		field(21,port);
		field(22,user);
		FrmSetFocus(form,FrmGetObjectIndex(form,20));
	}
}

static void disconnect(void)
{
	Err err;
	MemSet(pass,sizeof pass,0);
	if (active) call(CLOSE,0);
	if (sock >= 0) NetLibSocketClose(ref,sock,SysTicksPerSecond(),&err);
	if (opened) NetLibClose(ref,false);
	sock=-1;
	control=active=opened=false;
	state=HOME;
}

static void stop(Char *s)
{
	disconnect();
	show(100);
	if (s) FrmCustomAlert(200,s,NULL,NULL);
}

static void draw(void)
{
	RectangleType area = {{0,15},{160,126}};
	UInt16 i;
	WinEraseRectangle(&area,0);
	if (state == SHELL) {
		call(DRAW,(UInt32)display);
		for (i=0;i<ROWS*COLS;++i)
			if (display[i]!=' ') {
				Coord x = 2+(i%COLS)*6;
				Coord w = FntCharWidth(display[i]);
				WinDrawChars((Char *)&display[i],1,x+(6-w)/2,16+(i/COLS)*11);
			}
		if (display[i]<ROWS) WinDrawLine(2+display[i+1]*6,26+display[i]*11,7+display[i+1]*6,26+display[i]*11);
	} else if (state==PASSWORD) {
		WinDrawChars("Password",8,6,38);
		for (i=0;i<StrLen(pass);i++) WinDrawChars("*",1,6+(i%24)*6,54+(i/24)*11);
	} else {
		Char *s = state==LOGIN ? "Signing in..." : "Connecting...";
		WinDrawChars(s,StrLen(s),6,38);
	}
}

static void connect_host(void)
{
	Err err, iferr=0;
	NetSocketAddrINType addr;
	NetHostInfoPtr hi;
	Int32 n = StrAToI(text(21));
	if (!*text(20) || n<1 || n>65535 || (!mode && !*text(22))) {
		FrmCustomAlert(200,"Enter a host, port and SSH user.",NULL,NULL);
		return;
	}
	StrCopy(host,text(20)); StrCopy(user,text(22)); StrCopy(port,text(21));
	call(RESET,mode);
	if (!mode) {
		active=true;
		if (!seed()) { stop("Install a private pWhelk Seed database for SSH."); return; }
	}
	state=HANDSHAKE;
	show(101);
	draw();
	if (SysLibFind("Net.lib",&ref)) goto fail;
	err=NetLibOpen(ref,&iferr);
	if (err && err!=netErrAlreadyOpen) goto fail;
	opened=true;
	if (iferr) goto fail;
	hi=NetLibGetHostByName(ref,host,&dns,TIMEOUT,&err);
	if (!hi || !hi->addrListP || !hi->addrListP[0]) goto fail;
	MemSet(&addr,sizeof addr,0);
	addr.family=netSocketAddrINET;
	addr.port=n;
	MemMove(&addr.addr,hi->addrListP[0],4);
	sock=NetLibSocketOpen(ref,netSocketAddrINET,netSocketTypeStream,0,TIMEOUT,&err);
	if (sock<0 || NetLibSocketConnect(ref,sock,(NetSocketAddrType *)&addr,sizeof addr,TIMEOUT,&err)<0) goto fail;
	if (mode) state=SHELL;
	started=TimGetSeconds();
	draw();
	return;
fail:
	stop("Could not connect.");
}

static void poll_session(void)
{
	Char fp[96];
	Int32 n;
	if (state==HOME || state==PASSWORD) return;
	if (state==SHELL) {
		n=call(POLL,0);
		if (n<0) stop("Connection closed.");
		else if (n) draw();
		return;
	}
	if (TimGetSeconds()-started>90) { stop("SSH timed out."); return; }
	n=ssh(state==LOGIN ? 2 : 1,fp,sizeof fp);
	if (n<0) { stop(state==LOGIN ? "SSH login failed." : "SSH handshake failed."); return; }
	if (!n) return;
	if (state==HANDSHAKE) {
		if (FrmCustomAlert(201,host,fp,NULL)!=1) { stop(NULL); return; }
		state=PASSWORD;
	} else {
		MemSet(pass,sizeof pass,0);
		state=SHELL;
	}
	draw();
}

static void key(UInt16 k)
{
	if (k==linefeedChr) k=13;
	if (state==PASSWORD) {
		UInt16 len=StrLen(pass);
		if (k==13) { started=TimGetSeconds(); state=LOGIN; }
		else if (k==8 && len) pass[len-1]=0;
		else if (k>=32 && k<127 && len<sizeof pass-1) pass[len]=k;
		draw();
	} else if (state==SHELL) {
		if (k==pageUpChr) k=256+38;
		else if (k==pageDownChr) k=256+40;
		else if (k==8 && !mode) k=127;
		else if (k>127) return;
		if (control) {
			k &= 31;
			control=false;
			CtlSetValue(object(33),0);
		}
		call(KEY,k);
		draw();
	}
}

static void button(UInt16 id)
{
	switch (id) {
	case 10: case 11: case 12:
		mode=id-10;
		field(21,mode ? "23" : "22");
		break;
	case 30: connect_host(); break;
	case 31: key(27); break;
	case 32: key(9); break;
	case 33: control=CtlGetValue(object(33)); break;
	case 34: key(13); break;
	case 35: stop(NULL); break;
	}
}

UInt32 PilotMain(UInt16 cmd, MemPtr params, UInt16 flags)
{
	EventType e;
	if (cmd!=sysAppLaunchCmdNormalLaunch) return 0;
	if (armlet_load()) { FrmCustomAlert(200,"pWhelk needs Palm OS 5 and free memory.",NULL,NULL); return 0; }
	StrCopy(port,"22");
	show(100);
	do {
		EvtGetEvent(&e,state==HOME ? evtWaitForever : 2);
		if (e.eType==keyDownEvent && (state==PASSWORD || state==SHELL)
			&& (!(e.data.keyDown.modifiers & commandKeyMask) ||
			e.data.keyDown.chr==pageUpChr || e.data.keyDown.chr==pageDownChr))
			key(e.data.keyDown.chr);
		else if (!SysHandleEvent(&e)) {
			if (e.eType==ctlSelectEvent) button(e.data.ctlSelect.controlID);
			else if (e.eType==frmUpdateEvent && state!=HOME) { FrmDrawForm(form); draw(); }
			else FrmDispatchEvent(&e);
		}
		if (e.eType!=appStopEvent) poll_session();
	} while (e.eType!=appStopEvent);
	disconnect();
	FrmCloseAllForms();
	armlet_free();
	return 0;
}
