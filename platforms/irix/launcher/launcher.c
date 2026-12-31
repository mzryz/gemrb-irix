// SPDX-FileCopyrightText: 2026 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

/* gemrb-launcher: chooses a game and its settings, then starts GemRB.
   For IRIX 6.5 with Motif 1.2.

   Everything it writes is in ~/.gemrb-launcher: "settings", and for every game
   a GemRB.cfg made afresh at each start, a log and a cache folder. A GemRB.cfg
   in the game's folder is only read, to begin with the same choices.

   "gemrb-launcher.defaults" next to this program can give other first values,
   in the same form as "settings", plus GAME.import=FILE (a GemRB.cfg to read)
   and program=FILE (GemRB itself), and cores=1 to keep memory dumps of crashes. */
#include "SDL_x11sgivc.h"

#include <X11/Shell.h>
#include <Xm/CascadeB.h>
#include <Xm/FileSB.h>
#include <Xm/Form.h>
#include <Xm/Frame.h>
#include <Xm/Label.h>
#include <Xm/MessageB.h>
#include <Xm/Protocols.h>
#include <Xm/PushB.h>
#include <Xm/RowColumn.h>
#include <Xm/Separator.h>
#include <Xm/Text.h>
#include <Xm/ToggleB.h>
#include <Xm/Xm.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define PATHLEN 1024
#define GAMES   4

enum { GL,
       WIDTH,
       HEIGHT,
       FULLSCREEN,
       SKIP,
       FPS,
       CAP,
       TEXMEM,
       QUICKSAVES,
       CHEATS,
       NUMSET };
static const char* setname[NUMSET] = { "opengl", "width", "height", "fullscreen", "skipfilms",
				       "showfps", "maxfps", "texturemem", "quicksaves", "cheats" };
/* the same settings in a GemRB.cfg, as far as they are worth taking over */
static const char* cfgname[NUMSET] = { NULL, "Width", "Height", NULL, "SkipIntroVideos",
				       "DrawFPS", "CapFPS", NULL, "MultipleQuickSaves", NULL };

typedef struct {
	const char *id, *title;
	char folder[PATHLEN], import[PATHLEN];
	const char* type; /* for GemRB; NULL if the folder isn't right */
	int saved; /* has settings of its own */
	int set[NUMSET];
	Widget toggle, label;
} Game;

static Game games[GAMES] = {
	{ "bg1", "Baldur's Gate" },
	{ "bg2", "Baldur's Gate II" },
	{ "iwd1", "Icewind Dale" },
	{ "iwd2", "Icewind Dale II" }
};
static int cur = -1, advanced, haveGL, cores;
static char home[PATHLEN], dir[PATHLEN], exedir[PATHLEN], program[PATHLEN];
static char root[PATHLEN]; /* where the package is, if GemRB comes from one */

static XtAppContext app;
static Display* dpy;
static Widget top, status, playB, saveB, logB, advB, advFrame, advBelow, buttons;
static Widget glM, resM, capM, texM, fullT, skipT, fpsT, quickT, cheatT;
static Widget texL;
static pid_t child;
static int browsing;

typedef struct {
	int w, h;
} Res;
static Res sizes[64];
static int numsizes;

/* ---------- small helpers ---------- */

static void join(char* to, const char* a, const char* b)
{
	snprintf(to, PATHLEN, "%s/%s", a, b);
}

static int isfile(const char* p)
{
	struct stat s;
	return stat(p, &s) == 0 && S_ISREG(s.st_mode);
}

static char* trim(char* s)
{
	char* e;
	while (isspace((unsigned char) *s)) s++;
	e = s + strlen(s);
	while (e > s && isspace((unsigned char) e[-1])) *--e = 0;
	return s;
}

static XmString str(const char* s)
{
	return XmStringCreateLtoR((char*) s, XmSTRING_DEFAULT_CHARSET);
}

static void setlabel(Widget w, const char* s)
{
	XmString x = str(s);
	XtVaSetValues(w, XmNlabelString, x, NULL);
	XmStringFree(x);
}

static void say(const char* fmt, ...)
{
	char b[PATHLEN + 200];
	va_list a;
	va_start(a, fmt);
	vsnprintf(b, sizeof b, fmt, a);
	va_end(a);
	setlabel(status, b);
}

static int isdir(const char* p)
{
	struct stat s;
	return stat(p, &s) == 0 && S_ISDIR(s.st_mode);
}

/* The folders that a game writes to.  Returns 0 and its path if one can't be written. */
static int writable(const char* folder, char* bad)
{
	static const char* names[] = { "save", "mpsave", "temp", "tempsave", "characters", "portraits" };
	DIR* d;
	struct dirent* e;
	int i, ok = 1;

	strcpy(bad, folder);
	if (access(folder, W_OK) != 0 || !(d = opendir(folder))) return 0;
	while (ok && (e = readdir(d))) {
		for (i = 0; i < (int) XtNumber(names); i++) {
			if (strcasecmp(e->d_name, names[i]) != 0) continue;
			join(bad, folder, e->d_name);
			if (isdir(bad) && access(bad, W_OK) != 0) ok = 0;
			break;
		}
	}
	closedir(d);
	return ok;
}

/* ---------- which game is in a folder ---------- */

static unsigned le(const unsigned char* p, int n)
{
	unsigned v = 0;
	while (n--) v = v << 8 | p[n];
	return v;
}

static int findkey(const char* folder, char* path)
{
	DIR* d = opendir(folder);
	struct dirent* e;
	int ok = 0;
	if (!d) return 0;
	while (!ok && (e = readdir(d))) {
		if (strcasecmp(e->d_name, "chitin.key") == 0) {
			join(path, folder, e->d_name);
			ok = isfile(path);
		}
	}
	closedir(d);
	return ok;
}

/* The same rules as in GemRB's own GUIScripts/GAME/Autodetect.py. Returns the
   number of the game and its GemRB name, or -1. */
static int recognise(const char* folder, const char** type)
{
	static const struct {
		const char* name;
		unsigned type;
	} want[] = {
		{ "STARTPOS", 0x3f4 }, { "STARTARE", 0x3f4 }, { "KITLIST", 0x3f4 }, { "SONGLIST", 0x3f4 }, { "EXPTABLE", 0x3f4 }, { "MUSIC", 0x3f4 }, { "SUBRACES", 0x3f4 }, { "TRACKING", 0x3f4 }, { "CHMB1A1", 0x3e8 }, { "START", 0x3ea }
	};
	enum { POS,
	       ARE,
	       KIT,
	       SONG,
	       EXP,
	       MUS,
	       SUB,
	       TRACK,
	       CHMB,
	       START,
	       N };
	int has[N] = { 0 }, i;
	unsigned char head[24], r[14];
	char path[PATHLEN];
	unsigned n;
	FILE* f;

	*type = NULL;
	if (!folder[0] || !findkey(folder, path) || !(f = fopen(path, "rb"))) return -1;
	if (fread(head, 1, 24, f) == 24 && memcmp(head, "KEY V1  ", 8) == 0 && fseek(f, (long) le(head + 20, 4), SEEK_SET) == 0) {
		for (n = le(head + 12, 4); n > 0 && fread(r, 1, 14, f) == 14; n--) {
			unsigned t = le(r + 8, 2);
			if (t != 0x3f4 && t != 0x3e8 && t != 0x3ea) continue;
			for (i = 0; i < N; i++) {
				if (t == want[i].type && strncasecmp((char*) r, want[i].name, 8) == 0) has[i] = 1;
			}
		}
	}
	fclose(f);
	if (!has[POS] || !has[ARE] || !has[START]) return -1;
	if (has[EXP] && has[MUS] && has[SUB]) {
		*type = "iwd2";
		return 3;
	}
	if (has[EXP] && has[MUS]) {
		*type = has[CHMB] && has[TRACK] ? "how" : "iwd";
		return 2;
	}
	if (has[KIT] && has[SONG]) {
		*type = "bg2";
		return 1;
	}
	*type = "bg1";
	return 0;
}

/* ---------- settings ---------- */

static void import(Game* g)
{
	char path[PATHLEN], line[2048], *v;
	FILE* f;
	int i;

	if (g->saved) return;
	if (g->import[0])
		strcpy(path, g->import);
	else if (g->folder[0])
		join(path, g->folder, "GemRB.cfg");
	else
		return;
	if (!isfile(path) || !(f = fopen(path, "r"))) return;
	while (fgets(line, sizeof line, f)) {
		if (line[0] == '#' || !(v = strchr(line, '='))) continue;
		*v++ = 0;
		for (i = 0; i < NUMSET; i++) {
			if (cfgname[i] && strcasecmp(trim(line), cfgname[i]) == 0) g->set[i] = atoi(v);
		}
	}
	fclose(f);
}

static void load(const char* path, int own)
{
	char line[PATHLEN + 100], *k, *v, *s;
	FILE* f = fopen(path, "r");
	int i, j;

	if (!f) return;
	while (fgets(line, sizeof line, f)) {
		if (line[0] == '#' || !(v = strchr(line, '='))) continue;
		*v++ = 0;
		k = trim(line);
		v = trim(v);
		if (strcmp(k, "program") == 0)
			snprintf(program, PATHLEN, "%s", v);
		else if (strcmp(k, "advanced") == 0)
			advanced = atoi(v);
		else if (strcmp(k, "cores") == 0)
			cores = atoi(v);
		for (i = 0; i < GAMES; i++) {
			Game* g = &games[i];
			if (strcmp(k, "game") == 0 && strcmp(v, g->id) == 0) cur = i;
			if (!(s = strchr(k, '.')) || strncmp(k, g->id, s - k) || g->id[s - k]) continue;
			s++;
			if (strcmp(s, "folder") == 0)
				snprintf(g->folder, PATHLEN, "%s", v);
			else if (strcmp(s, "import") == 0)
				snprintf(g->import, PATHLEN, "%s", v);
			for (j = 0; j < NUMSET; j++) {
				if (strcmp(s, setname[j]) == 0) {
					g->set[j] = atoi(v);
					if (own) g->saved = 1;
				}
			}
		}
	}
	fclose(f);
}

static int save(void)
{
	char path[PATHLEN], tmp[PATHLEN];
	FILE* f;
	int i, j, bad;

	join(path, dir, "settings");
	join(tmp, dir, "settings.new");
	if (!(f = fopen(tmp, "w"))) {
		say("Cannot write %s: %s", tmp, strerror(errno));
		return 0;
	}
	fprintf(f, "# written by gemrb-launcher\n");
	if (cur >= 0) fprintf(f, "game=%s\n", games[cur].id);
	fprintf(f, "advanced=%d\n", advanced);
	for (i = 0; i < GAMES; i++) {
		if (!games[i].folder[0]) continue;
		fprintf(f, "%s.folder=%s\n", games[i].id, games[i].folder);
		for (j = 0; j < NUMSET; j++) fprintf(f, "%s.%s=%d\n", games[i].id, setname[j], games[i].set[j]);
	}
	bad = ferror(f);
	if (fclose(f) || bad || rename(tmp, path)) {
		say("Cannot write %s: %s", path, strerror(errno));
		return 0;
	}
	for (i = 0; i < GAMES; i++)
		if (games[i].folder[0]) games[i].saved = 1;
	return 1;
}

static void findsizes(void)
{
	static const Res usual[] = { { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 1024 }, { 1600, 1200 } };
	int s = DefaultScreen(dpy), W = DisplayWidth(dpy, s), H = DisplayHeight(dpy, s), i, j, n = 0;
	const SGIVC_Format* f = SGIVC_Check(dpy, s) ? SGIVC_List(dpy, s, &n) : NULL;

	if (!f) n = XtNumber(usual);
	for (i = 0; i < n && numsizes < 60; i++) {
		int w = f ? f[i].width : usual[i].w, h = f ? f[i].height : usual[i].h;
		/* the desktop keeps its size, so nothing larger can be shown */
		if (w < 640 || h < 480 || w > W || h > H || w > 2 * h || (f && f[i].fields > 1)) continue;
		for (j = 0; j < numsizes; j++)
			if (sizes[j].w == w && sizes[j].h == h) break;
		if (j < numsizes) continue;
		for (j = numsizes++; j > 0 && (sizes[j - 1].w > w || (sizes[j - 1].w == w && sizes[j - 1].h > h)); j--)
			sizes[j] = sizes[j - 1];
		sizes[j].w = w;
		sizes[j].h = h;
	}
	if (!numsizes) sizes[numsizes++] = usual[0];
}

static int sizeok(int g, const Res* r)
{
	return g != 3 || (r->w >= 800 && r->h >= 600); /* IWD2 has no windows for 640x480 */
}

/* ---------- the window ---------- */

/* Chooses the entry with this value; the first one that can be used if there is none */
static int choose(Widget menu, int value)
{
	Widget pull, *kids, pick = NULL;
	Cardinal n, i;
	XtPointer v;
	Boolean on;

	XtVaGetValues(menu, XmNsubMenuId, &pull, NULL);
	XtVaGetValues(pull, XmNchildren, &kids, XmNnumChildren, &n, NULL);
	for (i = 0; i < n; i++) {
		XtVaGetValues(kids[i], XmNuserData, &v, XmNsensitive, &on, NULL);
		if (!on) continue;
		if (!pick || (int) (long) v == value) pick = kids[i];
		if ((int) (long) v == value) break;
	}
	if (!pick) return value;
	XtVaSetValues(menu, XmNmenuHistory, pick, NULL);
	XtVaGetValues(pick, XmNuserData, &v, NULL);
	return (int) (long) v;
}

static void shorten(char* to, const char* p)
{
	char b[PATHLEN];
	size_t n = strlen(home);
	if (n > 1 && strncmp(p, home, n) == 0 && (p[n] == '/' || !p[n]))
		snprintf(b, sizeof b, "~%s", p + n);
	else
		snprintf(b, sizeof b, "%s", p);
	n = strlen(b);
	if (n > 44)
		sprintf(to, "...%s", b + n - 41);
	else
		strcpy(to, b);
}

static void show(void)
{
	Widget pull, *kids;
	Cardinal n, i;
	char b[100];
	int g;

	for (g = 0; g < GAMES; g++) {
		XmToggleButtonSetState(games[g].toggle, g == cur, False);
		XtSetSensitive(games[g].toggle, games[g].type != NULL);
		if (games[g].type)
			shorten(b, games[g].folder);
		else
			strcpy(b, games[g].folder[0] ? "not found - choose its folder" : "choose its folder");
		setlabel(games[g].label, b);
	}
	XtSetSensitive(playB, cur >= 0);
	XtSetSensitive(logB, cur >= 0);
	if (cur < 0) return;
	XtVaGetValues(resM, XmNsubMenuId, &pull, NULL);
	XtVaGetValues(pull, XmNchildren, &kids, XmNnumChildren, &n, NULL);
	for (i = 0; i < n && i < (Cardinal) numsizes; i++) XtSetSensitive(kids[i], sizeok(cur, &sizes[i]));
	{
		int* s = games[cur].set;
		if (!haveGL) s[GL] = 0;
		s[GL] = choose(glM, s[GL]);
		i = (Cardinal) choose(resM, s[WIDTH] * 10000 + s[HEIGHT]);
		s[WIDTH] = (int) i / 10000;
		s[HEIGHT] = (int) i % 10000;
		s[CAP] = choose(capM, s[CAP]);
		s[TEXMEM] = choose(texM, s[TEXMEM]);
		XmToggleButtonSetState(fullT, s[FULLSCREEN] != 0, False);
		XmToggleButtonSetState(skipT, s[SKIP] != 0, False);
		XmToggleButtonSetState(fpsT, s[FPS] != 0, False);
		XmToggleButtonSetState(quickT, s[QUICKSAVES] != 0, False);
		XmToggleButtonSetState(cheatT, s[CHEATS] != 0, False);
		XtSetSensitive(texM, s[GL] != 0);
		XtSetSensitive(texL, s[GL] != 0);
	}
}

static void changed(void)
{
	say("%s", "");
}

static void on_game(Widget w, XtPointer c, XtPointer x)
{
	cur = (int) (long) c;
	changed();
	show();
}

static void on_toggle(Widget w, XtPointer c, XtPointer x)
{
	if (cur >= 0) games[cur].set[(int) (long) c] = XmToggleButtonGetState(w) != 0;
	changed();
}

static void on_option(Widget w, XtPointer c, XtPointer x)
{
	XtPointer v;
	int n, what = (int) (long) c;
	if (cur < 0) return;
	XtVaGetValues(w, XmNuserData, &v, NULL);
	n = (int) (long) v;
	if (what == WIDTH) {
		games[cur].set[WIDTH] = n / 10000;
		games[cur].set[HEIGHT] = n % 10000;
	} else
		games[cur].set[what] = n;
	changed();
	show();
}

static void on_save(Widget w, XtPointer c, XtPointer x)
{
	if (save()) say("Settings saved.");
}

static void layout(void)
{
	XmString s;
	Widget form = XtParent(advFrame);
	Boolean on = XtIsManaged(form);
	/* otherwise the window keeps room for both arrangements */
	if (on) XtUnmanageChild(form);
	if (advanced) {
		XtManageChild(advFrame);
		XtVaSetValues(advBelow, XmNtopWidget, advFrame, NULL);
	} else {
		XtVaSetValues(advBelow, XmNtopWidget, advB, NULL);
		XtUnmanageChild(advFrame);
	}
	s = str(advanced ? "Advanced <<" : "Advanced >>");
	XtVaSetValues(advB, XmNlabelString, s, NULL);
	XmStringFree(s);
	if (on) XtManageChild(form);
	if (XtIsRealized(top)) {
		XtWidgetGeometry want;
		Dimension h;
		XtQueryGeometry(advFrame, NULL, &want);
		XtVaGetValues(top, XmNheight, &h, NULL);
		XtVaSetValues(top, XmNheight, (Dimension) (advanced ? h + want.height + 8 : h - want.height - 8), NULL);
	}
}

static void on_advanced(Widget w, XtPointer c, XtPointer x)
{
	advanced = !advanced;
	layout();
}

static void on_quit(Widget w, XtPointer c, XtPointer x)
{
	exit(0);
}

/* ---------- messages and the log ---------- */

static void gone(Widget w, XtPointer c, XtPointer x)
{
	XtDestroyWidget(XtParent(w)); /* the dialog's shell */
}

static void closelog(Widget w, XtPointer c, XtPointer x)
{
	XtDestroyWidget((Widget) c);
}

static void on_log(Widget w, XtPointer c, XtPointer x)
{
	char path[PATHLEN], name[40], title[100], *buf;
	Widget shell, form, text, b;
	const long most = 200000;
	long n, from = 0, i, o = 0;
	Arg a[12];
	int k = 0;
	FILE* f;

	if (cur < 0) return;
	sprintf(name, "%s.log", games[cur].id);
	join(path, dir, name);
	if (!(f = fopen(path, "r"))) {
		say("%s has no log yet.", games[cur].title);
		return;
	}
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	if (n > most) {
		from = n - most;
		n = most;
	}
	buf = XtMalloc(n + 1);
	fseek(f, from, SEEK_SET);
	n = (long) fread(buf, 1, n, f);
	fclose(f);
	for (i = 0; i < n; i++) { /* nothing that a text window can't show */
		unsigned char ch = buf[i];
		if (ch == '\n' || ch == '\t' || (ch >= 32 && ch < 127)) buf[o++] = ch;
	}
	buf[o] = 0;

	sprintf(title, "GemRB log: %s", games[cur].title);
	shell = XtVaAppCreateShell("log", "GemrbLauncher", topLevelShellWidgetClass, dpy,
				   XmNtitle, title, XmNiconName, "GemRB log", XmNdeleteResponse, XmDESTROY, NULL);
	form = XtVaCreateWidget("form", xmFormWidgetClass, shell, XmNhorizontalSpacing, 8, XmNverticalSpacing, 8, NULL);
	b = XtVaCreateManagedWidget("Close", xmPushButtonWidgetClass, form, XmNbottomAttachment, XmATTACH_FORM,
				    XmNrightAttachment, XmATTACH_FORM, NULL);
	XtAddCallback(b, XmNactivateCallback, closelog, (XtPointer) shell);
	XtSetArg(a[k], XmNeditMode, XmMULTI_LINE_EDIT);
	k++;
	XtSetArg(a[k], XmNeditable, False);
	k++;
	XtSetArg(a[k], XmNcursorPositionVisible, False);
	k++;
	XtSetArg(a[k], XmNrows, 28);
	k++;
	XtSetArg(a[k], XmNcolumns, 100);
	k++;
	text = XmCreateScrolledText(form, "text", a, k);
	XtVaSetValues(XtParent(text), XmNtopAttachment, XmATTACH_FORM, XmNleftAttachment, XmATTACH_FORM,
		      XmNrightAttachment, XmATTACH_FORM, XmNbottomAttachment, XmATTACH_WIDGET, XmNbottomWidget, b, NULL);
	XmTextSetString(text, buf);
	XtFree(buf);
	XtManageChild(text);
	XtManageChild(form);
	XtPopup(shell, XtGrabNone);
	XmTextShowPosition(text, XmTextGetLastPosition(text));
}

/* after the message has gone, or the main window would come up over the log */
static void logsoon(XtPointer c, XtIntervalId* id)
{
	on_log(NULL, NULL, NULL);
}

static void on_viewlog(Widget w, XtPointer c, XtPointer x)
{
	XtAppAddTimeOut(app, 400, logsoon, NULL);
}

static void message(const char* text, int withlog)
{
	Arg a[8];
	int k = 0;
	XmString m = str(text), t = str("GemRB"), l = str("View log"), c = str("Close");
	Widget d;

	XtSetArg(a[k], XmNmessageString, m);
	k++;
	XtSetArg(a[k], XmNdialogTitle, t);
	k++;
	XtSetArg(a[k], XmNdialogStyle, XmDIALOG_PRIMARY_APPLICATION_MODAL);
	k++;
	XtSetArg(a[k], XmNautoUnmanage, False);
	k++;
	if (withlog) {
		XtSetArg(a[k], XmNokLabelString, l);
		k++;
		XtSetArg(a[k], XmNcancelLabelString, c);
		k++;
	}
	d = XmCreateErrorDialog(top, "message", a, k);
	XtUnmanageChild(XmMessageBoxGetChild(d, XmDIALOG_HELP_BUTTON));
	if (withlog)
		XtAddCallback(d, XmNokCallback, on_viewlog, NULL);
	else
		XtUnmanageChild(XmMessageBoxGetChild(d, XmDIALOG_CANCEL_BUTTON));
	XtAddCallback(d, XmNokCallback, gone, NULL);
	XtAddCallback(d, XmNcancelCallback, gone, NULL);
	XmStringFree(m);
	XmStringFree(t);
	XmStringFree(l);
	XmStringFree(c);
	XtManageChild(d);
}

/* ---------- choosing a folder ---------- */

static void on_folder(Widget w, XtPointer c, XtPointer x)
{
	XmFileSelectionBoxCallbackStruct* s = (XmFileSelectionBoxCallbackStruct*) x;
	char path[PATHLEN], key[PATH_MAX + PATHLEN], b[PATHLEN + 300], *p, *t = NULL;
	const char* type;
	struct stat st;
	Game* g = &games[browsing];
	int found;

	if (!XmStringGetLtoR(s->value, XmSTRING_DEFAULT_CHARSET, &t) || !t) return;
	snprintf(path, sizeof path, "%s", t);
	XtFree(t);
	/* a folder, or a file in it */
	if ((stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) && (p = strrchr(path, '/'))) *p = 0;
	for (p = path + strlen(path); p > path + 1 && p[-1] == '/';) *--p = 0;

	if (strstr(path, "/..") && realpath(path, key)) snprintf(path, sizeof path, "%s", key);

	found = recognise(path, &type);
	if (found != browsing) {
		if (found >= 0)
			snprintf(b, sizeof b, "That folder holds %s, not %s:\n%s", games[found].title, g->title, path);
		else if (findkey(path, key))
			snprintf(b, sizeof b, "The game in this folder isn't %s:\n%s", g->title, path);
		else
			snprintf(b, sizeof b, "There is no game in this folder:\n%s\n\nPlease open the folder that holds the file chitin.key.", path);
		message(b, 0);
		return;
	}
	strcpy(g->folder, path);
	g->type = type;
	g->import[0] = 0;
	import(g);
	cur = browsing;
	XtDestroyWidget(XtParent(w));
	show();
	if (!writable(path, key)) {
		snprintf(b, sizeof b, "%s was found, but you may not write to this folder:\n%s\n\nThe game can't save there until its owner is changed.", g->title, key);
		message(b, 0);
	} else
		say("%s found.", g->title);
}

static void on_browse(Widget w, XtPointer c, XtPointer x)
{
	Arg a[8];
	char title[100];
	XmString t, d;
	Widget f;
	int k = 0;

	browsing = (int) (long) c;
	sprintf(title, "Folder of %s", games[browsing].title);
	t = str(title);
	d = str(games[browsing].type ? games[browsing].folder : home);
	XtSetArg(a[k], XmNdialogTitle, t);
	k++;
	XtSetArg(a[k], XmNdirectory, d);
	k++;
	XtSetArg(a[k], XmNdialogStyle, XmDIALOG_PRIMARY_APPLICATION_MODAL);
	k++;
	XtSetArg(a[k], XmNautoUnmanage, False);
	k++;
	f = XmCreateFileSelectionDialog(top, "folder", a, k);
	XmStringFree(t);
	XmStringFree(d);
	XtUnmanageChild(XmFileSelectionBoxGetChild(f, XmDIALOG_HELP_BUTTON));
	XtAddCallback(f, XmNokCallback, on_folder, NULL);
	XtAddCallback(f, XmNcancelCallback, gone, NULL);
	XtManageChild(f);
}

/* ---------- playing ---------- */

static int writecfg(const Game* g, const char* path, const char* cache)
{
	const int* s = g->set;
	FILE* f = fopen(path, "w");
	int bad;

	if (!f) return 0;
	fprintf(f, "# written by gemrb-launcher at every start\nGameType=%s\nGameName=%s\nGamePath=%s\nCachePath=%s\n",
		g->type, g->title, g->folder, cache);
	fprintf(f, "Width=%d\nHeight=%d\nBpp=32\nFullScreen=%d\n", s[WIDTH], s[HEIGHT], s[FULLSCREEN]);
	if (root[0]) fprintf(f, "GemRBPath=%s\nPluginsPath=%s/plugins\n", root, root);
	/* otherwise the game's own menu could still turn it on */
	if (!s[FULLSCREEN]) fprintf(f, "Full Screen=0\n");
	if (s[GL]) fprintf(f, "VideoDriver=gl\n");
	fprintf(f, "AudioDriver=sdlaudio\nTooltipDelay=500\nLogging=1\nLogColor=0\n");
	fprintf(f, "SkipIntroVideos=%d\nDrawFPS=%d\nCapFPS=%d\nMultipleQuickSaves=%d\nCheats=%d\nEnableCheatKeys=%d\n",
		s[SKIP], s[FPS], s[CAP], s[QUICKSAVES], s[CHEATS], s[CHEATS]);
	/* no volumes here: they would undo what is set in the game */
	bad = ferror(f);
	return fclose(f) == 0 && !bad;
}

static void ended(int st)
{
	char b[600], rld[PATHLEN], first[300] = "";
	Game* g = &games[cur];
	FILE* f;

	XtMapWidget(top);
	XRaiseWindow(dpy, XtWindow(top));
	if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
		say("%s has ended.", g->title);
		return;
	}
	join(rld, dir, "rld.log");
	if ((f = fopen(rld, "r"))) {
		if (!fgets(first, sizeof first, f)) first[0] = 0;
		fclose(f);
	}
	if (WIFSIGNALED(st) && (WTERMSIG(st) == SIGTERM || WTERMSIG(st) == SIGKILL || WTERMSIG(st) == SIGINT))
		sprintf(b, "%s was stopped from outside.", g->title);
	else if (WIFSIGNALED(st))
		sprintf(b, "%s has crashed (signal %d).", g->title, WTERMSIG(st));
	else if (first[0])
		sprintf(b, "GemRB could not be started:\n%s", first);
	else
		sprintf(b, "%s stopped with an error (%d).", g->title, WEXITSTATUS(st));
	strcat(b, "\n\nThe end of the log usually says why.");
	say("%s did not end normally.", g->title);
	message(b, 1);
}

static void watch(XtPointer c, XtIntervalId* id)
{
	int st;
	pid_t p = waitpid(child, &st, WNOHANG);
	if (p == child || (p < 0 && errno == ECHILD)) {
		child = 0;
		ended(p > 0 ? st : 0);
	} else
		XtAppAddTimeOut(app, 300, watch, NULL);
}

static void on_play(Widget w, XtPointer c, XtPointer x)
{
	static char pages[60], rldargs[PATHLEN + 40];
	char cfg[PATHLEN], log[PATHLEN], cache[PATHLEN], rld[PATHLEN], name[40];
	Game* g;
	int fd;

	if (cur < 0 || child) return;
	g = &games[cur];
	if (recognise(g->folder, &g->type) != cur) {
		g->type = NULL;
		message("The game's folder is not there any more.\nIs its disk mounted?", 0);
		return;
	}
	if (!program[0]) {
		message("GemRB itself was not found next to this launcher.", 0);
		return;
	}
	if (!save()) return;
	sprintf(name, "%s.cfg", g->id);
	join(cfg, dir, name);
	sprintf(name, "%s.log", g->id);
	join(log, dir, name);
	sprintf(name, "cache-%s", g->id);
	join(cache, dir, name);
	join(rld, dir, "rld.log");
	unlink(rld);
	mkdir(cache, 0755);
	if (!writecfg(g, cfg, cache) || (fd = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0) {
		say("Cannot write to %s: %s", dir, strerror(errno));
		return;
	}
	say("Starting %s...", g->title);
	XmUpdateDisplay(top);
	child = fork();
	if (child == 0) {
		dup2(fd, 1);
		dup2(fd, 2);
		if (fd > 2) close(fd);
		/* SGI's OpenGL needs SGI's own X libraries */
		if (root[0]) {
			static char lib[PATHLEN + 60], pyhome[PATHLEN + 40], pypath[2 * PATHLEN + 80];
			snprintf(lib, sizeof lib, "LD_LIBRARYN32_PATH=/usr/lib32:%s/lib", root);
			snprintf(pyhome, sizeof pyhome, "PYTHONHOME=%s/python", root);
			snprintf(pypath, sizeof pypath, "PYTHONPATH=%s/python/python37.zip:%s/python/lib-dynload", root, root);
			putenv(lib);
			putenv(pyhome);
			putenv(pypath);
			putenv("PYTHONNOUSERSITE=1");
			putenv("PYTHONDONTWRITEBYTECODE=1");
		} else
			putenv("LD_LIBRARYN32_PATH=/usr/lib32:/usr/sgug/lib32");
		putenv("SDL_VIDEO_X11_NODIRECTCOLOR=1");
		snprintf(rldargs, sizeof rldargs, "_RLD_ARGS=-log %s", rld);
		putenv(rldargs);
		if (!cores) { /* they are 200 MB and end up in the game's folder */
			struct rlimit none = { 0, 0 };
			setrlimit(RLIMIT_CORE, &none);
		}
		if (g->set[TEXMEM]) {
			sprintf(pages, "GEMRB_GL_PAGES=%d", g->set[TEXMEM]); /* a page is 1 MB */
			putenv(pages);
		}
		if (chdir(g->folder) == 0) execl(program, program, "-c", cfg, (char*) NULL);
		fprintf(stderr, "Cannot start %s: %s\n", program, strerror(errno));
		_exit(127);
	}
	close(fd);
	if (child < 0) {
		child = 0;
		say("Cannot start GemRB: %s", strerror(errno));
		return;
	}
	XWithdrawWindow(dpy, XtWindow(top), DefaultScreen(dpy));
	XtAppAddTimeOut(app, 300, watch, NULL);
}

/* ---------- building the window ---------- */

typedef struct {
	const char* text;
	int value;
} Choice;

/* A label and an option menu under "above" */
static Widget option(Widget form, Widget above, const char* text, const Choice* c, int n, int what, Widget* label)
{
	Widget pull, menu, b, l;
	Arg a[8];
	XmString s;
	int i, k = 0;

	pull = XmCreatePulldownMenu(form, "pull", NULL, 0);
	for (i = 0; i < n; i++) {
		s = str(c[i].text);
		b = XtVaCreateManagedWidget("choice", xmPushButtonWidgetClass, pull, XmNlabelString, s,
					    XmNuserData, (XtPointer) (long) c[i].value, NULL);
		XmStringFree(s);
		XtAddCallback(b, XmNactivateCallback, on_option, (XtPointer) (long) what);
	}
	XtSetArg(a[k], XmNsubMenuId, pull);
	k++;
	XtSetArg(a[k], XmNtopAttachment, above ? XmATTACH_WIDGET : XmATTACH_FORM);
	k++;
	if (above) {
		XtSetArg(a[k], XmNtopWidget, above);
		k++;
	}
	XtSetArg(a[k], XmNleftAttachment, XmATTACH_POSITION);
	k++;
	XtSetArg(a[k], XmNleftPosition, 28);
	k++;
	menu = XmCreateOptionMenu(form, "menu", a, k);
	XtUnmanageChild(XmOptionLabelGadget(menu));
	s = str(text);
	l = XtVaCreateManagedWidget("label", xmLabelWidgetClass, form, XmNlabelString, s,
				    XmNtopAttachment, XmATTACH_OPPOSITE_WIDGET, XmNtopWidget, menu,
				    XmNbottomAttachment, XmATTACH_OPPOSITE_WIDGET, XmNbottomWidget, menu,
				    XmNleftAttachment, XmATTACH_FORM, NULL);
	XmStringFree(s);
	XtManageChild(menu);
	if (label) *label = l;
	return menu;
}

static Widget tick(Widget form, Widget above, int pos, const char* text, int what)
{
	XmString s = str(text);
	Widget t = XtVaCreateManagedWidget("tick", xmToggleButtonWidgetClass, form, XmNlabelString, s,
					   XmNtopAttachment, above ? XmATTACH_WIDGET : XmATTACH_FORM, XmNtopWidget, above,
					   XmNleftAttachment, XmATTACH_POSITION, XmNleftPosition, pos, NULL);
	XmStringFree(s);
	XtAddCallback(t, XmNvalueChangedCallback, on_toggle, (XtPointer) (long) what);
	return t;
}

/* A titled frame under "above"; returns the form in it */
static Widget section(Widget parent, Widget above, const char* title)
{
	Widget f = XtVaCreateManagedWidget("frame", xmFrameWidgetClass, parent,
					   XmNtopAttachment, above ? XmATTACH_WIDGET : XmATTACH_FORM, XmNtopWidget, above,
					   XmNleftAttachment, XmATTACH_FORM, XmNrightAttachment, XmATTACH_FORM, NULL);
	XmString s = str(title);
	XtVaCreateManagedWidget("title", xmLabelWidgetClass, f, XmNlabelString, s,
				XmNchildType, XmFRAME_TITLE_CHILD, NULL);
	XmStringFree(s);
	return XtVaCreateManagedWidget("inside", xmFormWidgetClass, f, XmNhorizontalSpacing, 8, XmNverticalSpacing, 4, NULL);
}

static Widget button(Widget form, int col, const char* text, XtCallbackProc cb)
{
	XmString s = str(text);
	Widget b = XtVaCreateManagedWidget("button", xmPushButtonWidgetClass, form, XmNlabelString, s,
					   XmNleftAttachment, XmATTACH_POSITION, XmNleftPosition, col,
					   XmNrightAttachment, XmATTACH_POSITION, XmNrightPosition, col + 1,
					   XmNtopAttachment, XmATTACH_FORM, XmNbottomAttachment, XmATTACH_FORM, NULL);
	XmStringFree(s);
	XtAddCallback(b, XmNactivateCallback, cb, NULL);
	return b;
}

static void build(void)
{
	static const Choice draw[] = { { "OpenGL (graphics card)", 1 }, { "Software (processor)", 0 } };
	static const Choice caps[] = { { "Automatic", 0 }, { "20 a second", 20 }, { "30 a second", 30 }, { "60 a second", 60 } };
	static const Choice mem[] = { { "Automatic (40 MB)", 0 }, { "8 MB", 8 }, { "16 MB", 16 }, { "24 MB", 24 }, { "64 MB", 64 } };
	Choice res[64];
	char names[64][20];
	Widget form, in, w, *kids;
	int i;

	form = XtVaCreateWidget("main", xmFormWidgetClass, top, XmNhorizontalSpacing, 10, XmNverticalSpacing, 8, NULL);

	in = section(form, NULL, "Game");
	for (i = 0, w = NULL; i < GAMES; i++) {
		Widget b;
		XmString s = str("Browse...");
		b = XtVaCreateManagedWidget("browse", xmPushButtonWidgetClass, in, XmNlabelString, s,
					    XmNtopAttachment, w ? XmATTACH_WIDGET : XmATTACH_FORM, XmNtopWidget, w,
					    XmNrightAttachment, XmATTACH_FORM, NULL);
		XmStringFree(s);
		XtAddCallback(b, XmNactivateCallback, on_browse, (XtPointer) (long) i);
		s = str(games[i].title);
		games[i].toggle = XtVaCreateManagedWidget("game", xmToggleButtonWidgetClass, in, XmNlabelString, s,
							  XmNindicatorType, XmONE_OF_MANY,
							  XmNtopAttachment, XmATTACH_OPPOSITE_WIDGET, XmNtopWidget, b,
							  XmNbottomAttachment, XmATTACH_OPPOSITE_WIDGET, XmNbottomWidget, b,
							  XmNleftAttachment, XmATTACH_FORM, NULL);
		XmStringFree(s);
		XtAddCallback(games[i].toggle, XmNvalueChangedCallback, on_game, (XtPointer) (long) i);
		games[i].label = XtVaCreateManagedWidget("folder", xmLabelWidgetClass, in,
							 XmNalignment, XmALIGNMENT_BEGINNING, XmNrecomputeSize, False, XmNwidth, 330,
							 XmNtopAttachment, XmATTACH_OPPOSITE_WIDGET, XmNtopWidget, b,
							 XmNbottomAttachment, XmATTACH_OPPOSITE_WIDGET, XmNbottomWidget, b,
							 XmNleftAttachment, XmATTACH_POSITION, XmNleftPosition, 28,
							 XmNrightAttachment, XmATTACH_WIDGET, XmNrightWidget, b, NULL);
		w = b;
	}

	in = section(form, XtParent(in), "Display");
	glM = option(in, NULL, "Drawing:", draw, XtNumber(draw), GL, NULL);
	if (!haveGL) {
		Widget pull;
		XtVaGetValues(glM, XmNsubMenuId, &pull, NULL);
		XtVaGetValues(pull, XmNchildren, &kids, NULL);
		XtSetSensitive(kids[0], False);
	}
	for (i = 0; i < numsizes; i++) {
		sprintf(names[i], "%d x %d", sizes[i].w, sizes[i].h);
		res[i].text = names[i];
		res[i].value = sizes[i].w * 10000 + sizes[i].h;
	}
	resM = option(in, glM, "Resolution:", res, numsizes, WIDTH, NULL);
	fullT = tick(in, resM, 28, "Full screen", FULLSCREEN);

	in = section(form, XtParent(in), "Options");
	skipT = tick(in, NULL, 0, "Skip the opening films", SKIP);
	fpsT = tick(in, NULL, 50, "Show the frame rate", FPS);

	{
		XmString s = str("Advanced >>");
		advB = XtVaCreateManagedWidget("advanced", xmPushButtonWidgetClass, form, XmNlabelString, s,
					       XmNrecomputeSize, False, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, XtParent(in),
					       XmNleftAttachment, XmATTACH_FORM, NULL);
		XmStringFree(s);
		XtAddCallback(advB, XmNactivateCallback, on_advanced, NULL);
	}
	in = section(form, advB, "Advanced");
	advFrame = XtParent(in);
	capM = option(in, NULL, "Highest frame rate:", caps, XtNumber(caps), CAP, NULL);
	texM = option(in, capM, "Texture memory:", mem, XtNumber(mem), TEXMEM, &texL);
	quickT = tick(in, texM, 0, "Keep several quick saves", QUICKSAVES);
	cheatT = tick(in, texM, 50, "Cheat keys", CHEATS);

	advBelow = XtVaCreateManagedWidget("line", xmSeparatorWidgetClass, form, XmNtopAttachment, XmATTACH_WIDGET,
					   XmNtopWidget, advB, XmNleftAttachment, XmATTACH_FORM, XmNrightAttachment, XmATTACH_FORM, NULL);
	buttons = XtVaCreateManagedWidget("buttons", xmFormWidgetClass, form, XmNfractionBase, 4, XmNhorizontalSpacing, 4,
					  XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, advBelow,
					  XmNleftAttachment, XmATTACH_FORM, XmNrightAttachment, XmATTACH_FORM, NULL);
	playB = button(buttons, 0, "Play", on_play);
	saveB = button(buttons, 1, "Save settings", on_save);
	logB = button(buttons, 2, "View log", on_log);
	button(buttons, 3, "Quit", on_quit);
	status = XtVaCreateManagedWidget("status", xmLabelWidgetClass, form, XmNalignment, XmALIGNMENT_BEGINNING,
					 XmNrecomputeSize, False, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, buttons,
					 XmNleftAttachment, XmATTACH_FORM, XmNrightAttachment, XmATTACH_FORM,
					 XmNbottomAttachment, XmATTACH_FORM, NULL);
	changed();
	show();
	layout();
	XtVaSetValues(form, XmNinitialFocus, buttons, XmNdefaultButton, playB, NULL);
	XtVaSetValues(buttons, XmNinitialFocus, playB, NULL);
	XtManageChild(form);
}

/* ---------- start ---------- */

static void findself(const char* arg)
{
	char p[PATHLEN], real[PATH_MAX], *path, *e, *s;

	p[0] = 0;
	if (strchr(arg, '/'))
		snprintf(p, sizeof p, "%s", arg);
	else if ((path = getenv("PATH")) && (path = strdup(path))) {
		for (s = strtok_r(path, ":", &e); s; s = strtok_r(NULL, ":", &e)) {
			join(p, s, arg);
			if (access(p, X_OK) == 0 && isfile(p)) break;
			p[0] = 0;
		}
		free(path);
	}
	if (!p[0] || !realpath(p, real)) strcpy(real, "./x");
	*strrchr(real, '/') = 0;
	snprintf(exedir, PATHLEN, "%s", real[0] ? real : "/");
}

int main(int argc, char** argv)
{
	static String fallback[] = {
		"*sgiMode: True", "*useSchemes: all", "*keyboardFocusPolicy: explicit",
		"*log*text.fontList: -*-screen-medium-r-normal--13-*-*-*-*-*-iso8859-1,fixed", NULL
	};
	char p[PATHLEN];
	const char* h = getenv("HOME");
	int i, a, b, c;

	snprintf(home, sizeof home, "%s", h ? h : ".");
	join(dir, home, ".gemrb-launcher");
	mkdir(dir, 0755);
	findself(argv[0]);

	XtSetLanguageProc(NULL, NULL, NULL);
	top = XtVaAppInitialize(&app, "GemrbLauncher", NULL, 0, &argc, argv, fallback,
				XmNtitle, "GemRB", XmNiconName, "GemRB", XmNallowShellResize, True, NULL);
	dpy = XtDisplay(top);
	fcntl(ConnectionNumber(dpy), F_SETFD, FD_CLOEXEC);
	haveGL = XQueryExtension(dpy, "GLX", &a, &b, &c);
	findsizes();

	for (i = 0; i < GAMES; i++) {
		games[i].set[GL] = haveGL;
		games[i].set[WIDTH] = 800;
		games[i].set[HEIGHT] = 600;
		games[i].set[FULLSCREEN] = 1;
	}
	join(p, exedir, "gemrb-launcher.defaults");
	load(p, 0);
	join(p, dir, "settings");
	load(p, 1);
	if (!program[0]) {
		join(program, exedir, "gemrb");
		if (!isfile(program)) join(program, exedir, "run/bin/gemrb");
	}
	if (access(program, X_OK) != 0) program[0] = 0;
	if (program[0] == '/') {
		strcpy(root, program);
		*strrchr(root, '/') = 0;
		join(p, root, "plugins");
		if (!isdir(p)) root[0] = 0;
	}
	for (i = 0; i < GAMES; i++) {
		if (recognise(games[i].folder, &games[i].type) != i) games[i].type = NULL;
		import(&games[i]);
	}
	if (cur >= 0 && !games[cur].type) cur = -1;
	for (i = 0; cur < 0 && i < GAMES; i++)
		if (games[i].type) cur = i;

	build();
	XtRealizeWidget(top);
	if (cur < 0)
		say("Press Browse... to show where a game is.");
	else if (!program[0])
		say("GemRB itself was not found next to this launcher.");
	XtAppMainLoop(app);
	return 0;
}
