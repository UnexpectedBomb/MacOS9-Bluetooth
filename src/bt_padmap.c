/*
 * bt_padmap.c -- see bt_padmap.h. Pure arithmetic over the caller's buffers, so it is
 * safe at secondary interrupt level. The descriptor comes from the device: every read is
 * bounded by its length, and every field by the size of the report.
 */
#include "bt_padmap.h"

#define kMaxIds     16
#define kMaxUsages  16
#define kMaxStack   4
#define kMaxBits    4096        /* more than any report this stack carries */

typedef struct {
    unsigned short page;
    long           lmin, lmax;
    unsigned long  umax;        /* the maximum read as unsigned */
    unsigned long  size, count;
    unsigned char  id;
} Globals;

typedef struct {
    unsigned char  id;
    unsigned short bits;
} IdBits;

static void NoField(BTPadField *f)
{
    f->bit = BT_PAD_NO_FIELD;
    f->size = 0;
    f->reportId = 0;
    f->min = 0;
    f->max = 0;
}

static void SetField(BTPadField *f, const Globals *g, unsigned long bit)
{
    if (f->bit != BT_PAD_NO_FIELD) return;          /* the first one declared wins */
    if (g->size == 0 || g->size > 16) return;
    f->bit = (unsigned short)bit;
    f->size = (unsigned char)g->size;
    f->reportId = g->id;
    f->min = g->lmin;
    /* A common slip: a maximum of 255 written in one byte, which reads as -1. */
    f->max = (g->lmax < g->lmin) ? (long)g->umax : g->lmax;
}

static IdBits *BitsFor(IdBits *ids, short *n, unsigned char id)
{
    short i;
    for (i = 0; i < *n; i++) if (ids[i].id == id) return &ids[i];
    if (*n >= kMaxIds) return 0;
    ids[*n].id = id;
    ids[*n].bits = 0;
    return &ids[(*n)++];
}

static void Control(BTPadMap *map, const Globals *g, unsigned long usage, unsigned long bit)
{
    unsigned long page = usage >> 16, u = usage & 0xFFFFUL;

    if (page == 0x01) {
        if (u == 0x30) SetField(&map->x, g, bit);
        else if (u == 0x31) SetField(&map->y, g, bit);
        else if (u == 0x32) SetField(&map->second[0][0], g, bit);
        else if (u == 0x35) SetField(&map->second[0][1], g, bit);
        else if (u == 0x33) SetField(&map->second[1][0], g, bit);
        else if (u == 0x34) SetField(&map->second[1][1], g, bit);
        else if (u == 0x39) SetField(&map->hat, g, bit);
        else if (u >= 0x90 && u <= 0x93) SetField(&map->dpad[u - 0x90], g, bit);
    } else if (page == 0x09 && u >= 1 && u <= BT_PAD_BUTTONS) {
        SetField(&map->button[u - 1], g, bit);
        if ((short)u > map->nButtons) map->nButtons = (short)u;
    } else if (page == 0x06 && u == 0x20) {
        SetField(&map->battery, g, bit);
    }
}

int BT_PadMapParse(const unsigned char *desc, unsigned short len, BTPadMap *map)
{
    Globals        g, stack[kMaxStack];
    IdBits         ids[kMaxIds];
    unsigned long  usage[kMaxUsages], uMin = 0, uMax = 0;
    short          nIds = 0, nUsage = 0, haveRange = 0, sp = 0, depth = 0, padDepth = 0;
    unsigned short i = 0;
    short          k;

    if (desc == 0 || map == 0) return 0;
    NoField(&map->x);
    NoField(&map->y);
    NoField(&map->hat);
    NoField(&map->battery);
    for (k = 0; k < 4; k++) NoField(&map->dpad[k]);
    for (k = 0; k < BT_PAD_BUTTONS; k++) NoField(&map->button[k]);
    map->nButtons = 0;
    for (k = 0; k < 4; k++) NoField(&map->second[k >> 1][k & 1]);
    map->stick = -1;

    g.page = 0; g.lmin = 0; g.lmax = 0; g.umax = 0; g.size = 0; g.count = 0; g.id = 0;

    while (i < len) {
        unsigned char  item = desc[i++];
        unsigned short n = (unsigned short)(item & 0x03), b;
        unsigned long  u = 0;
        long           s;

        if (item == 0xFE) {                         /* long item: size, tag, data */
            if (i >= len) break;
            i = (unsigned short)(i + 2 + desc[i]);
            continue;
        }
        if (n == 3) n = 4;
        if ((unsigned long)i + n > len) break;
        for (b = 0; b < n; b++) u |= (unsigned long)desc[i + b] << (8 * b);
        i = (unsigned short)(i + n);
        s = (n == 1) ? (long)(signed char)u : (n == 2) ? (long)(short)u : (long)(int)u;

        switch (item & 0xFC) {
        case 0x04: g.page = (unsigned short)u; break;
        case 0x14: g.lmin = s; break;
        case 0x24: g.lmax = s; g.umax = u; break;
        case 0x74: g.size = u; break;
        case 0x84: g.id = (unsigned char)u; break;
        case 0x94: g.count = u; break;
        case 0xA4: if (sp < kMaxStack) stack[sp++] = g; break;
        case 0xB4: if (sp > 0) g = stack[--sp]; break;

        /* A four-byte usage carries its own page. */
        case 0x08:
            if (nUsage < kMaxUsages)
                usage[nUsage++] = (n == 4) ? u : (((unsigned long)g.page << 16) | u);
            break;
        case 0x18: uMin = (n == 4) ? u : (((unsigned long)g.page << 16) | u); break;
        case 0x28:
            uMax = (n == 4) ? u : (((unsigned long)g.page << 16) | u);
            haveRange = 1;
            break;

        case 0xA0:                                  /* collection */
            depth++;
            /* Joystick, gamepad or multi-axis controller. */
            if (padDepth == 0 && u == 0x01 && nUsage > 0
                && (usage[0] == 0x00010004UL || usage[0] == 0x00010005UL
                    || usage[0] == 0x00010008UL))
                padDepth = depth;
            nUsage = 0; haveRange = 0;
            break;
        case 0xC0:
            if (depth == padDepth) padDepth = 0;
            if (depth > 0) depth--;
            nUsage = 0; haveRange = 0;
            break;

        case 0x80: {                                /* input */
            IdBits        *ib = BitsFor(ids, &nIds, g.id);
            unsigned long  f;
            if (ib == 0 || g.size > kMaxBits || g.count > kMaxBits
                || g.size * g.count > (unsigned long)(kMaxBits - ib->bits))
                return 0;                           /* nonsense: trust none of it */
            /* A variable field, not constant padding and not an array. */
            if (padDepth != 0 && (u & 0x03) == 0x02) {
                for (f = 0; f < g.count; f++) {
                    unsigned long us;
                    if (haveRange) {
                        us = uMin + f;
                        if (us > uMax) break;
                    } else if (nUsage > 0) {
                        us = usage[f < (unsigned long)nUsage ? f : (unsigned long)nUsage - 1];
                    } else break;
                    Control(map, &g, us, ib->bits + f * g.size);
                }
            }
            ib->bits = (unsigned short)(ib->bits + g.size * g.count);
            nUsage = 0; haveRange = 0;
            break;
        }
        case 0x90:                                  /* output, feature: not our reports */
        case 0xB0:
            nUsage = 0; haveRange = 0;
            break;
        default:
            break;
        }
    }

    return map->nButtons > 0 || map->hat.bit != BT_PAD_NO_FIELD
        || map->x.bit != BT_PAD_NO_FIELD || map->dpad[0].bit != BT_PAD_NO_FIELD;
}

unsigned short BT_PadCollect(unsigned char *buf, unsigned short cap, unsigned short at,
                             unsigned short len, unsigned char byte)
{
    if (at >= cap) return 0;
    buf[at] = byte;
    return (unsigned short)((len != 0 && (unsigned long)at + 1 == len) ? len : 0);
}

/* The value is a sequence of { type 0x22, string } sequences. Returns the header's size,
 * 0 if it is not a sequence or string that fits. */
static unsigned short ElementHeader(const unsigned char *p, unsigned short len,
                                    unsigned char *type, unsigned short *body)
{
    unsigned short head;
    if (len < 2) return 0;
    *type = (unsigned char)(p[0] >> 3);
    if (*type != 4 && *type != 6) return 0;
    if ((p[0] & 7) == 5) { head = 2; *body = p[1]; }
    else if ((p[0] & 7) == 6 && len >= 3) {
        head = 3;
        *body = (unsigned short)(((unsigned short)p[1] << 8) | p[2]);
    } else return 0;
    if ((unsigned long)head + *body > len) return 0;
    return head;
}

unsigned short BT_PadFindDescriptor(const unsigned char *attr, unsigned short len,
                                    const unsigned char **desc)
{
    unsigned char  type;
    unsigned short head, body, left;
    const unsigned char *p;

    if (attr == 0 || desc == 0) return 0;
    head = ElementHeader(attr, len, &type, &body);
    if (head == 0 || type != 6) return 0;
    p = attr + head;
    left = body;
    while (left > 0) {
        unsigned short inner;
        head = ElementHeader(p, left, &type, &inner);
        if (head == 0 || type != 6) return 0;
        if (inner >= 2 && p[head] == 0x08 && p[head + 1] == 0x22) {
            const unsigned char *q = p + head + 2;
            unsigned short text, h = ElementHeader(q, (unsigned short)(inner - 2), &type, &text);
            if (h == 0 || type != 4) return 0;
            *desc = q + h;
            return text;
        }
        p += head + inner;
        left = (unsigned short)(left - head - inner);
    }
    return 0;
}

/* Reads one field. Returns 0 if this report does not carry it. */
static int Read(const BTPadField *f, const unsigned char *p, unsigned short len, long *v)
{
    unsigned short skip, i;
    unsigned long  raw = 0;

    if (f->bit == BT_PAD_NO_FIELD || len < 2 || p[0] != HIDP_DATA_INPUT) return 0;
    if (f->reportId != 0 && p[1] != f->reportId) return 0;
    skip = (unsigned short)(f->reportId != 0 ? 2 : 1);
    if ((unsigned long)f->bit + f->size > (unsigned long)(len - skip) * 8) return 0;
    for (i = 0; i < f->size; i++) {
        unsigned short at = (unsigned short)(f->bit + i);
        if (p[skip + (at >> 3)] & (1 << (at & 7))) raw |= 1UL << i;
    }
    if (f->min < 0 && (raw & (1UL << (f->size - 1))))
        *v = (long)raw - (long)(1UL << f->size);
    else
        *v = (long)raw;
    return 1;
}

int BT_PadDecode(const BTPadMap *map, const unsigned char *p, unsigned short len,
                 BTHidReport *out)
{
    /* Two orders are in common use. Android's, on pads that declare 15 or 16 buttons and
     * leave some unused; and the PC one, which PlayStation pads share. */
    static const unsigned char kAndroid[BT_PAD_BUTTONS] = {
        0x28, 0x2C, 0,    0xE2, 0xE0, 0,    0xE1, 0x2B,
        0xE0, 0,    0x29, 0x13, 0,    0,    0,    0
    };
    static const unsigned char kPC[BT_PAD_BUTTONS] = {
        0xE0, 0x2C, 0x28, 0xE2, 0xE1, 0x2B, 0xE0, 0,
        0x29, 0x13, 0,    0,    0,    0,    0,    0
    };
    const unsigned char *keys;
    BTHidReport r;
    long        v;
    short       i, any = 0, up = 0, down = 0, left = 0, right = 0;

    if (map == 0 || p == 0 || out == 0) return 0;
    keys = (map->nButtons >= 15) ? kAndroid : kPC;

    r.mods = 0; r.nKeys = 0; r.rollover = 0;
    r.consumer = 0; r.consumerRaw = 0; r.hasConsumer = 0;
    for (i = 0; i < BT_BOOT_MAX_KEYS; i++) r.keys[i] = 0;

    if (Read(&map->hat, p, len, &v)) {
        any = 1;
        v -= map->hat.min;
        if (map->hat.max - map->hat.min == 3) v *= 2;       /* four directions only */
        if (v >= 0 && v <= 7) {                             /* outside: centred */
            up    = (short)(v == 7 || v <= 1);
            right = (short)(v >= 1 && v <= 3);
            down  = (short)(v >= 3 && v <= 5);
            left  = (short)(v >= 5);
        }
    }
    /* A stick counts in the outer quarter at each end. */
    if (Read(&map->x, p, len, &v)) {
        long range = map->x.max - map->x.min;
        any = 1;
        if (4 * (v - map->x.min) < range) left = 1;
        if (4 * (map->x.max - v) < range) right = 1;
    }
    if (Read(&map->y, p, len, &v)) {
        long range = map->y.max - map->y.min;
        any = 1;
        if (4 * (v - map->y.min) < range) up = 1;
        if (4 * (map->y.max - v) < range) down = 1;
    }
    if (Read(&map->dpad[0], p, len, &v)) { any = 1; if (v) up = 1; }
    if (Read(&map->dpad[1], p, len, &v)) { any = 1; if (v) down = 1; }
    if (Read(&map->dpad[2], p, len, &v)) { any = 1; if (v) right = 1; }
    if (Read(&map->dpad[3], p, len, &v)) { any = 1; if (v) left = 1; }

    /* Directions first: a full key array then drops a button, never a direction.
     * Opposite ones, d-pad against stick, cancel out. */
    if (up && !down)    r.keys[r.nKeys++] = 0x52;
    if (down && !up)    r.keys[r.nKeys++] = 0x51;
    if (left && !right) r.keys[r.nKeys++] = 0x50;
    if (right && !left) r.keys[r.nKeys++] = 0x4F;

    for (i = 0; i < BT_PAD_BUTTONS; i++) {
        unsigned char k = keys[i];
        if (!Read(&map->button[i], p, len, &v)) continue;
        any = 1;
        if (v == 0 || k == 0) continue;
        if (k >= 0xE0) r.mods |= (unsigned char)(1 << (k - 0xE0));
        else if (r.nKeys < BT_BOOT_MAX_KEYS) r.keys[r.nKeys++] = k;
    }
    if (!any) return 0;
    *out = r;
    return 1;
}

#define kDeadZone   40          /* of 256: a stick at rest is seldom exactly centred */
#define kFullSpeed  1600L       /* mouse counts per second with the stick at its end */

/* An axis as -256..256 around its centre. Returns 0 if absent or its limits make no sense. */
static int Axis(const BTPadField *f, const unsigned char *p, unsigned short len, long *v)
{
    if (f->min < -65535L || f->max > 65535L || f->max <= f->min) return 0;
    if (!Read(f, p, len, v) || *v < f->min || *v > f->max) return 0;
    *v = ((*v - f->min) * 2 - (f->max - f->min)) * 256 / (f->max - f->min);
    return 1;
}

/* Slow near the centre for aiming, full speed at the end. */
static short Speed(long v)
{
    long m = (v < 0) ? -v : v;
    if (m <= kDeadZone) return 0;
    m = (m - kDeadZone) * 256 / (256 - kDeadZone);
    m = m * m / 256;
    return (short)(v < 0 ? -m : m);
}

int BT_PadPointerRead(BTPadMap *map, const unsigned char *p, unsigned short len,
                      BTPadPointer *s)
{
    static const unsigned char kAndroid[3] = { 14, 9, 8 };  /* stick, right, left trigger */
    static const unsigned char kPC[3]      = { 11, 7, 6 };
    const unsigned char *at;
    unsigned char held = 0;
    long  v[2][2], b;
    short i, have[2], rest[2], any = 0;

    if (map == 0 || p == 0 || s == 0) return 0;
    for (i = 0; i < 2; i++) {
        have[i] = (short)(Axis(&map->second[i][0], p, len, &v[i][0])
                          && Axis(&map->second[i][1], p, len, &v[i][1]));
        rest[i] = (short)(have[i] && v[i][0] > -64 && v[i][0] < 64
                          && v[i][1] > -64 && v[i][1] < 64);
    }
    if (map->stick < 0 && rest[0] != rest[1]) map->stick = (short)(rest[0] ? 0 : 1);
    if (map->stick >= 0 && have[map->stick]) {
        s->x = Speed(v[map->stick][0]);
        s->y = Speed(v[map->stick][1]);
        any = 1;
    }
    at = (map->nButtons >= 15) ? kAndroid : kPC;
    for (i = 0, have[0] = 0; i < 3; i++) {
        if (!Read(&map->button[at[i]], p, len, &b)) continue;
        have[0] = 1;
        if (b != 0) held |= (unsigned char)(i == 2 ? 2 : 1);
    }
    if (have[0]) { s->buttons = held; any = 1; }
    return any;
}

static short Step(long *carry, short speed, unsigned long ms)
{
    long n;
    if (speed == 0) { *carry = 0; return 0; }
    *carry += (long)speed * kFullSpeed * (long)ms;
    n = *carry / 256000L;
    *carry -= n * 256000L;
    return (short)n;
}

void BT_PadPointerMove(BTPadPointer *s, unsigned long ms, short *dx, short *dy)
{
    if (ms > 150) ms = 150;
    *dx = Step(&s->carryX, s->x, ms);
    *dy = Step(&s->carryY, s->y, ms);
}

int BT_PadBattery(const BTPadMap *map, const unsigned char *p, unsigned short len)
{
    long v, range;
    if (map == 0 || p == 0 || !Read(&map->battery, p, len, &v)) return -1;
    range = map->battery.max - map->battery.min;
    if (range <= 0 || v < map->battery.min || v > map->battery.max) return -1;
    return (int)((v - map->battery.min) * 100 / range);
}
