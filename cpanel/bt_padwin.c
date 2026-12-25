/*
 * bt_padwin.c -- the Gamepad Buttons window: what each control of a gamepad does, in
 * profiles the user names. Default is built into the driver and never changes: editing it
 * makes a new profile.
 *
 * Only the controls the pad says it has are listed. A pad gives its buttons numbers, not
 * names, so the row of whatever is held on the pad lights up. While the window is in front
 * the pad types nothing (BTPadShare.beat).
 *
 * The pop-ups are drawn with the Appearance Manager and answered with PopUpMenuSelect: one
 * menu serves every row, which the pop-up control does not support.
 */
#include <Appearance.h>
#include <Controls.h>
#include <ControlDefinitions.h>
#include <Events.h>
#include <Files.h>
#include <Folders.h>
#include <Fonts.h>
#include <Menus.h>
#include <Processes.h>
#include <Quickdraw.h>
#include <Resources.h>
#include <Script.h>
#include <Sound.h>
#include <ToolUtils.h>
#include <Memory.h>
#include <string.h>

#include "bt_padwin.h"

#define kWide        480
#define kRowTop      52
#define kRowH        24
#define kPopH        20
#define kPopW        120
#define kLabelW      92
#define kLeftCol     16
#define kRightCol    248

/* Menu IDs. Pop-up and hierarchical ones must stay below 236. */
enum {
    kMnAction = 200, kMnLetters, kMnDigits, kMnSymbols, kMnFKeys,
    kMnDir = 210, kMnSpeed, kMnProfile
};
enum { kRowButton = 0, kRowDpad, kRowStick1, kRowStick2, kRowSpeed };
#define kMaxRows  (BT_PAD_BUTTONS + 4)

typedef struct { Rect label, pop; short kind, index; unsigned long bit; } PadRow;
typedef struct { const char *name; unsigned char code; } Action;

static BTPadShare    *gSh;
static short          gSlot;
static unsigned long  gHi, gLo, gHeldDrawn;
static WindowPtr      gPadWin;
static Boolean        gActive;
static ControlHandle  gOK, gCancel;
static PadRow         gRows[kMaxRows];
static short          gNRows, gHigh;
static Rect           gProfPop;
static const char    *gDevName;
static BTPadProfile   gProf[BT_PADFILE_MAX];    /* of every pad; edited here, saved by OK */
static short          gNProf, gCur;             /* gCur -1 = Default */
static MenuHandle     gMAction, gMSub[4], gMDir, gMSpeed;

/* 0xFF = a dividing line, 0xFB..0xFE = the submenus. */
static const Action kRoot[] = {
    { "Nothing", BT_PADACT_NONE }, { "-", 0xFF },
    { "Click", BT_PADACT_LEFT }, { "Right click", BT_PADACT_RIGHT }, { "-", 0xFF },
    { "Return", 0x28 }, { "Space", 0x2C }, { "Tab", 0x2B }, { "Escape", 0x29 },
    { "Delete", 0x2A }, { "Enter", 0x58 }, { "-", 0xFF },
    { "Up arrow", 0x52 }, { "Down arrow", 0x51 }, { "Left arrow", 0x50 },
    { "Right arrow", 0x4F }, { "-", 0xFF },
    { "Shift", 0xE1 }, { "Control", 0xE0 }, { "Option", 0xE2 }, { "Command", 0xE3 },
    { "-", 0xFF },
    { "Letters", 0xFB }, { "Digits", 0xFC }, { "Symbols", 0xFD }, { "Function keys", 0xFE }
};
static const Action kSymbols[] = {
    { "Minus", 0x2D }, { "Equals", 0x2E }, { "[", 0x2F }, { "]", 0x30 }, { "\\", 0x31 },
    { ";", 0x33 }, { "'", 0x34 }, { "`", 0x35 }, { ",", 0x36 }, { ".", 0x37 }, { "/", 0x38 }
};
#define kCount(a) ((short)(sizeof(a) / sizeof((a)[0])))

static const char *const kDirNames[BT_PADDIR_COUNT] = {
    "Nothing", "Arrow keys", "Left/right only", "Up/down only", "W A S D", "Mouse pointer"
};
static const char *const kSpeedNames[BT_PAD_SPEEDS] = { "Slow", "Medium", "Fast", "Very fast" };
static const char *const kAndroidNames[BT_PAD_BUTTONS] = {
    "A", "B", "C", "X", "Y", "Z", "L", "R", "L2", "R2", "Select", "Start", "Home", "L3", "R3", ""
};
/* The four face buttons differ from maker to maker in this order, so they get no name. */
static const char *const kPCNames[BT_PAD_BUTTONS] = {
    "", "", "", "", "L", "R", "L2", "R2", "Select", "Start", "L3", "R3", "", "", "", ""
};

/* ---- small things ---- */

static void Pas(Str255 d, const char *s)
{
    short n = (short)strlen(s);
    if (n > 254) n = 254;
    d[0] = (unsigned char)n;
    BlockMoveData(s, &d[1], n);
}

static void Draw(const char *s) { Str255 t; Pas(t, s); DrawString(t); }

static const BTPadConfig *Config(void)
{
    return gCur >= 0 ? &gProf[gCur].cfg : &gSh->pad[gSlot].standard;
}

static void ActionName(unsigned char code, char *out)       /* 24 characters are enough */
{
    short i;
    for (i = 0; i < kCount(kRoot); i++)
        if (kRoot[i].code == code && code < 0xFB) { strcpy(out, kRoot[i].name); return; }
    for (i = 0; i < kCount(kSymbols); i++)
        if (kSymbols[i].code == code) { strcpy(out, kSymbols[i].name); return; }
    if (code >= 0x04 && code <= 0x1D) { out[0] = (char)('A' + code - 0x04); out[1] = 0; return; }
    if (code >= 0x1E && code <= 0x27) { out[0] = (char)('0' + (code - 0x1D) % 10); out[1] = 0; return; }
    if (code >= 0x3A && code <= 0x45) {
        short n = (short)(code - 0x39), k = 0;
        out[k++] = 'F';
        if (n >= 10) out[k++] = '1';
        out[k++] = (char)('0' + n % 10);
        out[k] = 0;
        return;
    }
    strcpy(out, "Other");
}

/* ---- the profiles ---- */

static Boolean FileSpecs(FSSpec *spec, FSSpec *tmp)
{
    short v;
    long  dir;
    OSErr e;
    if (FindFolder(kOnSystemDisk, kPreferencesFolderType, kDontCreateFolder, &v, &dir) != noErr)
        return false;
    e = FSMakeFSSpec(v, dir, BT_PADFILE_NAME, spec);
    if (e != noErr && e != fnfErr) return false;
    e = FSMakeFSSpec(v, dir, "\pBluetooth Gamepad tmp", tmp);
    return (Boolean)(e == noErr || e == fnfErr);
}

static void ProfilesLoad(void)
{
    FSSpec        spec, tmp;
    unsigned long hdr[3], i;
    long          n = (long)sizeof(hdr);
    short         ref;

    gNProf = 0;
    if (!FileSpecs(&spec, &tmp) || FSpOpenDF(&spec, fsRdPerm, &ref) != noErr) return;
    if (FSRead(ref, &n, hdr) == noErr
        && hdr[0] == BT_PADFILE_MAGIC && hdr[1] == BT_PADFILE_VERS) {
        for (i = 0; i < hdr[2] && gNProf < BT_PADFILE_MAX; i++) {
            n = (long)sizeof(BTPadProfile);
            if (FSRead(ref, &n, &gProf[gNProf]) != noErr) break;
            gProf[gNProf].name[BT_PADNAME_CHARS - 1] = 0;
            gNProf++;
        }
    }
    (void)FSClose(ref);
}

/* A new file, swapped in once it is whole. */
static Boolean ProfilesSave(void)
{
    FSSpec        spec, tmp;
    FInfo         fi;
    unsigned long hdr[3];
    long          n = (long)sizeof(hdr);
    short         ref;
    OSErr         e;

    if (!FileSpecs(&spec, &tmp)) return false;
    (void)FSpDelete(&tmp);
    if (FSpCreate(&tmp, 'BTcp', 'BTgp', smSystemScript) != noErr) return false;
    if (FSpOpenDF(&tmp, fsWrPerm, &ref) != noErr) return false;
    hdr[0] = BT_PADFILE_MAGIC;
    hdr[1] = BT_PADFILE_VERS;
    hdr[2] = (unsigned long)gNProf;
    e = FSWrite(ref, &n, hdr);
    n = (long)sizeof(BTPadProfile) * gNProf;
    if (e == noErr && n > 0) e = FSWrite(ref, &n, gProf);
    if (FSClose(ref) != noErr || e != noErr) { (void)FSpDelete(&tmp); return false; }
    if (FSpGetFInfo(&spec, &fi) == fnfErr) return (Boolean)(FSpRename(&tmp, spec.name) == noErr);
    if (FSpExchangeFiles(&tmp, &spec) != noErr) { (void)FSpDelete(&tmp); return false; }
    (void)FSpDelete(&tmp);
    return true;
}

/* To the running driver. The address goes in last and out first: it is what makes an entry
 * count, and the driver may look at any moment. */
static void Apply(void)
{
    short i, at = -1;
    for (i = 0; i < BT_PADSHARE_SETS; i++)
        if (gSh->set[i].hi == gHi && gSh->set[i].lo == gLo) { at = i; break; }
    if (at >= 0) gSh->set[at].hi = gSh->set[at].lo = 0;
    if (gCur < 0) return;
    for (i = 0; at < 0 && i < BT_PADSHARE_SETS; i++)
        if ((gSh->set[i].hi | gSh->set[i].lo) == 0) at = i;
    if (at < 0) at = 0;
    gSh->set[at].cfg = gProf[gCur].cfg;
    gSh->set[at].lo  = gLo;
    gSh->set[at].hi  = gHi;
}

static Boolean IsMine(short i) { return (Boolean)(gProf[i].hi == gHi && gProf[i].lo == gLo); }

static Boolean NameTaken(const char *nm)
{
    short i;
    if (strcmp(nm, "Default") == 0) return true;
    for (i = 0; i < gNProf; i++) if (IsMine(i) && strcmp(gProf[i].name, nm) == 0) return true;
    return false;
}

/* A copy of what is on screen, selected. No name: "Custom", "Custom 2"... */
static Boolean ProfileAdd(const char *nm)
{
    char auto_[BT_PADNAME_CHARS];
    if (gNProf >= BT_PADFILE_MAX) { SysBeep(1); return false; }
    if (nm == NULL) {
        short k = 2;
        strcpy(auto_, "Custom");
        while (NameTaken(auto_) && k < 100) {
            short n = 7;
            strcpy(auto_, "Custom ");
            if (k >= 10) auto_[n++] = (char)('0' + k / 10);
            auto_[n++] = (char)('0' + k % 10);
            auto_[n] = 0;
            k++;
        }
        nm = auto_;
    }
    memset(&gProf[gNProf], 0, sizeof(gProf[0]));
    gProf[gNProf].hi  = gHi;
    gProf[gNProf].lo  = gLo;
    gProf[gNProf].cfg = *Config();
    strncpy(gProf[gNProf].name, nm, BT_PADNAME_CHARS - 1);
    gCur = gNProf++;
    return true;
}

/* ---- drawing ---- */

static void DrawPopup(const Rect *r, const char *text)
{
    ThemeButtonDrawInfo info;
    Str255 t;
    info.state     = gActive ? kThemeStateActive : kThemeStateInactive;
    info.value     = kThemeButtonOff;
    info.adornment = kThemeAdornmentNone;
    (void)DrawThemeButton(r, kThemePopupButton, &info, NULL, NULL, NULL, 0);
    Pas(t, text);
    TruncString((short)(r->right - r->left - 34), t, truncEnd);
    MoveTo((short)(r->left + 10), (short)(r->top + 14));
    DrawString(t);
}

static void RowLabel(const PadRow *row, char *out)
{
    static const char *const kOther[] = { "", "D-pad", "Left stick", "Right stick", "Pointer speed" };
    const char *nm;
    short n = 0, num;
    if (row->kind != kRowButton) { strcpy(out, kOther[row->kind]); return; }
    num = (short)(row->index + 1);
    if (num >= 10) out[n++] = '1';
    out[n++] = (char)('0' + num % 10);
    out[n] = 0;
    nm = gSh->pad[gSlot].named ? kAndroidNames[row->index] : kPCNames[row->index];
    if (nm[0] != 0) { strcat(out, "  ("); strcat(out, nm); strcat(out, ")"); }
}

static void DrawLabel(const PadRow *row, Boolean held)
{
    static const RGBColor kLit = { 0x3333, 0x3333, 0x9999 };
    RGBColor fore;
    char s[24];
    RowLabel(row, s);
    GetForeColor(&fore);
    EraseRect(&row->label);
    if (held) {
        RGBForeColor(&kLit);
        PaintRect(&row->label);
        ForeColor(whiteColor);
        TextMode(srcOr);
    }
    MoveTo((short)(row->label.left + 4), (short)(row->label.top + 14));
    Draw(s);
    TextMode(srcOr);
    RGBForeColor(&fore);
}

static void DrawRowPopup(const PadRow *row)
{
    const BTPadConfig *c = Config();
    char s[24];
    switch (row->kind) {
    case kRowButton: ActionName(c->button[row->index], s); break;
    case kRowSpeed:  strcpy(s, kSpeedNames[c->speed < BT_PAD_SPEEDS ? c->speed : 1]); break;
    default: {
        unsigned char d = row->kind == kRowDpad ? c->dpad : c->stick[row->kind - kRowStick1];
        strcpy(s, kDirNames[d < BT_PADDIR_COUNT ? d : 0]);
    } }
    DrawPopup(&row->pop, s);
}

static void DrawAll(void)
{
    short i;
    SetPort(gPadWin);
    TextFont(systemFont); TextSize(12); TextFace(normal);
    EraseRect(&gPadWin->portRect);
    MoveTo(kLeftCol + 4, 27);
    Draw("Profile");
    DrawPopup(&gProfPop, gCur >= 0 ? gProf[gCur].name : "Default");
    gHeldDrawn = gSh->pad[gSlot].held;
    for (i = 0; i < gNRows; i++) {
        DrawLabel(&gRows[i], (Boolean)((gHeldDrawn & gRows[i].bit) != 0));
        DrawRowPopup(&gRows[i]);
    }
    TextFont(applFont); TextSize(10);
    MoveTo(kLeftCol + 4, (short)(gHigh - 52));
    Draw("Hold a button on the controller to light up its row.");
    MoveTo(kLeftCol + 4, (short)(gHigh - 20));
    { Str255 t; Pas(t, gDevName); TruncString(270, t, truncEnd); DrawString(t); }
    TextFont(systemFont); TextSize(12);
    DrawControls(gPadWin);
}

static void DrawHeldChanges(void)
{
    unsigned long now = gSh->pad[gSlot].held, diff = now ^ gHeldDrawn;
    short i;
    if (diff == 0) return;
    SetPort(gPadWin);
    for (i = 0; i < gNRows; i++)
        if (diff & gRows[i].bit) DrawLabel(&gRows[i], (Boolean)((now & gRows[i].bit) != 0));
    gHeldDrawn = now;
}

Boolean PadWindowUpdate(WindowPtr w)
{
    GrafPtr save;
    if (gPadWin == NULL || w != gPadWin) return false;
    GetPort(&save);
    BeginUpdate(w);
    DrawAll();
    EndUpdate(w);
    SetPort(save);
    return true;
}

/* ---- layout ---- */

static void AddRow(short kind, short index, unsigned long bit, short col, short line)
{
    PadRow *r = &gRows[gNRows++];
    short x = (short)(col ? kRightCol : kLeftCol), y = (short)(kRowTop + line * kRowH);
    r->kind = kind; r->index = index; r->bit = bit;
    SetRect(&r->label, x, y, (short)(x + kLabelW), (short)(y + kPopH));
    SetRect(&r->pop, (short)(x + kLabelW + 4), y, (short)(x + kLabelW + 4 + kPopW), (short)(y + kPopH));
}

static void Layout(void)
{
    unsigned long has = gSh->pad[gSlot].has;
    short i, n = 0, lines, k = 0;

    gNRows = 0;
    for (i = 0; i < BT_PAD_BUTTONS; i++) if (has & (1UL << i)) n++;
    lines = (short)((n + 1) / 2);
    for (i = 0; i < BT_PAD_BUTTONS; i++)
        if (has & (1UL << i)) {
            AddRow(kRowButton, i, 1UL << i, (short)(k >= lines), (short)(k >= lines ? k - lines : k));
            k++;
        }
    k = 0;
    if (has & BT_PADHELD_DPAD)   { AddRow(kRowDpad, 0, BT_PADHELD_DPAD, (short)(k & 1), (short)(lines + 1 + k / 2)); k++; }
    if (has & BT_PADHELD_STICK1) { AddRow(kRowStick1, 0, BT_PADHELD_STICK1, (short)(k & 1), (short)(lines + 1 + k / 2)); k++; }
    if (has & BT_PADHELD_STICK2) { AddRow(kRowStick2, 0, BT_PADHELD_STICK2, (short)(k & 1), (short)(lines + 1 + k / 2)); k++; }
    if (has & (BT_PADHELD_STICK1 | BT_PADHELD_STICK2))
                                 { AddRow(kRowSpeed, 0, 0, (short)(k & 1), (short)(lines + 1 + k / 2)); k++; }
    for (i = 0; i < gNRows; i++)                /* half a line between the two groups */
        if (gRows[i].kind != kRowButton) {
            OffsetRect(&gRows[i].label, 0, -kRowH / 2);
            OffsetRect(&gRows[i].pop, 0, -kRowH / 2);
        }
    gHigh = (short)(kRowTop + (lines + (k + 1) / 2) * kRowH + kRowH / 2 + 68);
}

/* ---- menus ---- */

static void AddItem(MenuHandle m, const char *name)
{
    Str255 t;
    if (name[0] == '-') { AppendMenu(m, "\p-"); return; }
    AppendMenu(m, "\px");                       /* then the text as it is: ; / ( are special */
    Pas(t, name);
    SetMenuItemText(m, CountMItems(m), t);
}

static void MenusMake(void)
{
    char  s[24];
    short i;
    gMAction = NewMenu(kMnAction, "\p");
    for (i = 0; i < 4; i++) gMSub[i] = NewMenu((short)(kMnLetters + i), "\p");
    for (i = 0; i < kCount(kRoot); i++) {
        AddItem(gMAction, kRoot[i].name);
        if (kRoot[i].code >= 0xFB && kRoot[i].code != 0xFF) {
            SetItemCmd(gMAction, (short)(i + 1), 0x1B);         /* hMenuCmd */
            SetItemMark(gMAction, (short)(i + 1), (short)(kMnLetters + kRoot[i].code - 0xFB));
        }
    }
    for (i = 0; i < 26; i++) { ActionName((unsigned char)(0x04 + i), s); AddItem(gMSub[0], s); }
    for (i = 0; i < 10; i++) { ActionName((unsigned char)(0x1E + i), s); AddItem(gMSub[1], s); }
    for (i = 0; i < kCount(kSymbols); i++) AddItem(gMSub[2], kSymbols[i].name);
    for (i = 0; i < 12; i++) { ActionName((unsigned char)(0x3A + i), s); AddItem(gMSub[3], s); }
    gMDir   = NewMenu(kMnDir, "\p");
    gMSpeed = NewMenu(kMnSpeed, "\p");
    for (i = 0; i < BT_PADDIR_COUNT; i++) AddItem(gMDir, kDirNames[i]);
    for (i = 0; i < BT_PAD_SPEEDS; i++)   AddItem(gMSpeed, kSpeedNames[i]);
    InsertMenu(gMAction, -1);
    for (i = 0; i < 4; i++) InsertMenu(gMSub[i], -1);
    InsertMenu(gMDir, -1);
    InsertMenu(gMSpeed, -1);
}

static void MenusDrop(void)
{
    short i;
    DeleteMenu(kMnAction); DisposeMenu(gMAction);
    for (i = 0; i < 4; i++) { DeleteMenu((short)(kMnLetters + i)); DisposeMenu(gMSub[i]); }
    DeleteMenu(kMnDir);   DisposeMenu(gMDir);
    DeleteMenu(kMnSpeed); DisposeMenu(gMSpeed);
}

static long Popup(MenuHandle m, const Rect *r, short item)
{
    Point p;
    long  got;
    p.h = r->left; p.v = r->top;
    LocalToGlobal(&p);
    got = PopUpMenuSelect(m, p.v, p.h, (short)(item > 0 ? item : 1));
    /* The beat stood still meanwhile: what the pad may have typed is not for us. */
    FlushEvents(keyDownMask | keyUpMask | autoKeyMask, 0);
    PadWindowBeat();
    return got;
}

/* Marks the current choice, asks, unmarks it. Returns the item, 0 for none. */
static short PickFrom(MenuHandle m, const Rect *r, short now)
{
    long got;
    CheckItem(m, now, true);
    got = Popup(m, r, now);
    CheckItem(m, now, false);
    return HiWord(got) != 0 ? LoWord(got) : 0;
}

/* Returns false if nothing was chosen. */
static Boolean PickAction(const Rect *r, unsigned char now, unsigned char *out)
{
    MenuHandle mark = NULL;
    short i, item = 0, root = 1;
    long  got;

    for (i = 0; i < kCount(kRoot); i++)
        if (kRoot[i].code == now && now < 0xFB) { mark = gMAction; item = root = (short)(i + 1); }
    if (mark == NULL) {
        short sub = -1;
        if (now >= 0x04 && now <= 0x1D)      { sub = 0; item = (short)(now - 0x03); }
        else if (now >= 0x1E && now <= 0x27) { sub = 1; item = (short)(now - 0x1D); }
        else if (now >= 0x3A && now <= 0x45) { sub = 3; item = (short)(now - 0x39); }
        else for (i = 0; i < kCount(kSymbols); i++)
            if (kSymbols[i].code == now) { sub = 2; item = (short)(i + 1); }
        if (sub >= 0) { mark = gMSub[sub]; root = (short)(kCount(kRoot) - 3 + sub); }
    }
    if (mark != NULL) CheckItem(mark, item, true);
    got = Popup(gMAction, r, root);
    if (mark != NULL) CheckItem(mark, item, false);
    item = LoWord(got);
    if (item <= 0) return false;
    switch (HiWord(got)) {
    case kMnAction:
        if (item > kCount(kRoot) || kRoot[item - 1].code >= 0xFB) return false;
        *out = kRoot[item - 1].code;
        return true;
    case kMnLetters: *out = (unsigned char)(0x03 + item); return true;
    case kMnDigits:  *out = (unsigned char)(0x1D + item); return true;
    case kMnSymbols:
        if (item > kCount(kSymbols)) return false;
        *out = kSymbols[item - 1].code;
        return true;
    case kMnFKeys:   *out = (unsigned char)(0x39 + item); return true;
    default: return false;
    }
}

static void ClickRow(const PadRow *row)
{
    BTPadConfig c = *Config();
    unsigned char *at;
    short item;

    if (row->kind == kRowButton) {
        if (!PickAction(&row->pop, c.button[row->index], &c.button[row->index])) return;
    } else {
        at = row->kind == kRowSpeed ? &c.speed
           : row->kind == kRowDpad  ? &c.dpad : &c.stick[row->kind - kRowStick1];
        /* A d-pad has no in-between to point with. */
        if (row->kind == kRowDpad) DisableItem(gMDir, BT_PADDIR_POINTER + 1);
        item = PickFrom(row->kind == kRowSpeed ? gMSpeed : gMDir, &row->pop, (short)(*at + 1));
        EnableItem(gMDir, BT_PADDIR_POINTER + 1);
        if (item <= 0) return;
        *at = (unsigned char)(item - 1);
    }
    if (memcmp(&c, Config(), sizeof(c)) == 0) return;
    if (gCur < 0 && !ProfileAdd(NULL)) return;      /* Default stays as it is */
    gProf[gCur].cfg = c;
    DrawAll();
}

static void ClickProfile(void)
{
    MenuHandle m = NewMenu(kMnProfile, "\p");
    short mine[BT_PADFILE_MAX], n = 0, i, item, now = 1;
    char  nm[BT_PADNAME_CHARS];

    AddItem(m, "Default");
    for (i = 0; i < gNProf; i++)
        if (IsMine(i)) {
            /* A name that starts with a hyphen would draw as a line. */
            if (gProf[i].name[0] == '-') gProf[i].name[0] = '_';
            AddItem(m, gProf[i].name);
            mine[n++] = i;
            if (i == gCur) now = (short)(n + 1);
        }
    AddItem(m, "-");
    AddItem(m, "Save As\311");
    AddItem(m, "Rename\311");
    AddItem(m, "Delete");
    if (gCur < 0) { DisableItem(m, (short)(n + 4)); DisableItem(m, (short)(n + 5)); }
    InsertMenu(m, -1);
    item = PickFrom(m, &gProfPop, now);
    DeleteMenu(kMnProfile);
    DisposeMenu(m);

    if (item <= 0) return;
    if (item == 1) gCur = -1;
    else if (item <= n + 1) gCur = mine[item - 2];
    else if (item == n + 3 || (item == n + 4 && gCur >= 0)) {
        Boolean rename = (Boolean)(item == n + 4);
        nm[0] = 0;
        if (!PanelAskName(rename ? "\pRename Profile" : "\pSave Profile As", "Name for this profile:",
                          rename ? gProf[gCur].name : "", nm)) return;
        if (nm[0] == '-') nm[0] = '_';
        if (rename && strcmp(nm, gProf[gCur].name) == 0) return;
        if (nm[0] == 0 || NameTaken(nm)) { SysBeep(1); return; }
        if (rename) strcpy(gProf[gCur].name, nm);
        else (void)ProfileAdd(nm);
    } else if (item == n + 5 && gCur >= 0) {
        for (i = gCur; i < gNProf - 1; i++) gProf[i] = gProf[i + 1];
        gNProf--;
        gCur = -1;
    }
    DrawAll();
}

/* ---- the window ---- */

void PadWindowBeat(void)
{
    ProcessSerialNumber me, front;
    Boolean same = false;
    if (gPadWin == NULL || gSh == NULL) return;
    if (GetCurrentProcess(&me) == noErr && GetFrontProcess(&front) == noErr)
        (void)SameProcess(&me, &front, &same);
    gSh->beat = same ? (TickCount() | 1UL) : 0;     /* behind another program, it types there */
}

static ControlHandle PushButton(short left, short right, const char *title)
{
    Rect r;
    Str255 t;
    SetRect(&r, left, (short)(gHigh - 32), right, (short)(gHigh - 12));
    Pas(t, title);
    return NewControl(gPadWin, &r, t, true, 0, 0, 1, pushButProc, 0);
}

short PadWindowRun(BTPadShare *sh, unsigned long hi, unsigned long lo, const char *deviceName)
{
    EventRecord e;
    Rect        r;
    Boolean     go = true, accepted = false;
    short       i, result = kPadWinCancelled;

    gSh = sh; gHi = hi; gLo = lo; gDevName = deviceName;
    gSlot = -1;
    for (i = 0; i < BT_PADSHARE_PADS; i++)
        if (sh->pad[i].hi == hi && sh->pad[i].lo == lo) gSlot = i;
    if (gSlot < 0) return kPadWinCancelled;

    ProfilesLoad();
    gCur = -1;
    for (i = 0; i < gNProf; i++) if (IsMine(i) && gProf[i].active) gCur = i;
    Layout();
    SetRect(&gProfPop, kLeftCol + kLabelW + 4, 13, kLeftCol + kLabelW + 4 + 200, 13 + kPopH);

    SetRect(&r, (short)((qd.screenBits.bounds.right - kWide) / 2),
                (short)((qd.screenBits.bounds.bottom - gHigh) / 2 + 10), 0, 0);
    r.right = (short)(r.left + kWide);
    r.bottom = (short)(r.top + gHigh);
    gPadWin = NewCWindow(NULL, &r, "\pGamepad Buttons", false, movableDBoxProc,
                         (WindowPtr)-1L, false, 0);
    if (gPadWin == NULL) return kPadWinCancelled;
    SetPort(gPadWin);
    (void)SetThemeWindowBackground(gPadWin, kThemeBrushDialogBackgroundActive, false);
    gOK     = PushButton(kWide - 90, kWide - 16, "OK");
    gCancel = PushButton(kWide - 176, kWide - 102, "Cancel");
    if (gOK != NULL) {
        Boolean isDef = true;
        (void)SetControlData(gOK, kControlEntireControl, kControlPushButtonDefaultTag,
                             sizeof(isDef), (Ptr)&isDef);
    }
    MenusMake();
    PanelMenusModal(true);
    gActive = true;
    PadWindowBeat();
    ShowWindow(gPadWin);
    DrawAll();

    while (go) {
        PadWindowBeat();
        DrawHeldChanges();
        if (!WaitNextEvent(mDownMask | keyDownMask | updateMask | activMask | osMask,
                           &e, 2, NULL)) continue;
        switch (e.what) {
        case updateEvt:
            if (!PadWindowUpdate((WindowPtr)e.message)) PanelRedraw();
            break;
        case activateEvt:
            if ((WindowPtr)e.message != gPadWin) break;
            gActive = (Boolean)((e.modifiers & activeFlag) != 0);
            if (gOK != NULL)     HiliteControl(gOK, gActive ? 0 : 255);
            if (gCancel != NULL) HiliteControl(gCancel, gActive ? 0 : 255);
            DrawAll();
            break;
        case keyDown: {
            char ch = (char)(e.message & charCodeMask);
            if (ch == 0x1B || (ch == '.' && (e.modifiers & cmdKey))) go = false;
            else if (ch == 0x0D || ch == 0x03) { accepted = true; go = false; }
            break;
        }
        case mouseDown: {
            WindowPtr     hit = NULL;
            ControlHandle c = NULL;
            Point         p = e.where;
            short         part = FindWindow(e.where, &hit);
            if (part == inMenuBar) { (void)MenuSelect(e.where); HiliteMenu(0); break; }
            if (part == inSysWindow) { SystemClick(&e, hit); break; }
            if (hit != gPadWin) break;
            if (part == inDrag) { DragWindow(gPadWin, e.where, &qd.screenBits.bounds); break; }
            if (part != inContent) break;
            SetPort(gPadWin);
            GlobalToLocal(&p);
            if (FindControl(p, gPadWin, &c) != 0 && c != NULL) {
                if (TrackControl(c, p, NULL) != 0) {
                    accepted = (Boolean)(c == gOK);
                    go = false;
                }
                break;
            }
            if (PtInRect(p, &gProfPop)) { ClickProfile(); break; }
            for (i = 0; i < gNRows; i++)
                if (PtInRect(p, &gRows[i].pop)) { ClickRow(&gRows[i]); break; }
            break;
        }
        default:
            break;
        }
    }

    if (accepted) {
        for (i = 0; i < gNProf; i++) if (IsMine(i)) gProf[i].active = (unsigned long)(i == gCur);
        Apply();
        result = ProfilesSave() ? kPadWinSaved : kPadWinNotSaved;
    }
    sh->beat = 0;
    MenusDrop();
    PanelMenusModal(false);
    DisposeWindow(gPadWin);
    gPadWin = NULL;
    PanelRedraw();
    return result;
}
