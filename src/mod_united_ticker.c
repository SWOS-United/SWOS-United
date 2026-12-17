/*
 * mod_united_ticker.c -- SWOS 2020's news ticker (render.cpp showNewsStr) in SWOS United: the
 * `ticker` mod, bin/mods/ticker, a fork mod (src/fork_mods.inc). SDL builds.
 *
 * Until 2026-11-05 OpenSWOS's (src/mod_ticker.c there, 0d924c1d); SWOS 2020's look and services
 * are United's, so it came here and OpenSWOS kept the pieces any mod uses: a menu's
 * "ticker_entry" (docs/MENUS.md §13, menus2020's main menu has one), ModApi_MenuTickerEntry,
 * ModApi_DrawText / TextWidth, ModApi_RestoreMenuBackground.
 *
 * A line of news scrolling right to left through that box, one item a pass, the next picked at
 * random, as SWOS 2020's. The news is JSON, "openswos-news":
 *
 *   { "format": "openswos-news", "version": 1,
 *     "items": [ { "text": "...", "link": "https://..." }, ... ] }
 *
 * read from the player's save/mods/ticker/news.json first, else the mod's own
 * data_json/ticker/news.json. The feed: SWOS 2020's ticker read tips.txt, which its launcher
 * downloaded from sensiblesoccer.de (a text line, then its link, a pair per item); here the
 * game fetches it itself, once a run, in the background (Https_StartAsync), and keeps it as
 * that JSON in the save folder -- never the .txt (docs/SWOS2020_MODS.md: "json is our format for
 * data"). Setting "speed": off / slow / normal / fast -- slow the default; OPTIONS -> GENERAL's NEWS AND TIPS
 * TICKER is ON (slow) / OFF, as SWOS 2020's, the faster two the ini's alone. Off: no
 * line on the main menu; the news is still fetched, for EXTRAS' lists (TIPS AND REVIEWS, STREAMS
 * AND VIDEOS).
 */
#include "mod_api.h"

#ifdef SWOS_SDL_BUILD

#include "mjson.h"
#include "united_ticker.h"
#include "https_client.h"
#include "gfx.h"
#include "menu_system.h"      /* MenuSystem_LogEntryRect, CalcMenuEntryAddress */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLUG "ticker"

enum { kMaxItems = 64, kTextLen = 160 };

static char    s_text[kMaxItems][kTextLen];
static int32_t s_count, s_loaded, s_item = -1;
static uint32_t s_seed = 0x2545F491u;

static uint32_t next_random(void)       /* (its own: the game's numbers are the match's) */
{
    s_seed ^= s_seed << 13;
    s_seed ^= s_seed >> 17;
    s_seed ^= s_seed << 5;
    return s_seed;
}

/* "openswos-news"'s items, each to `add`; a bad one skipped (mjson_find tells "no more" from "not
 * readable": mjson_get_string fails on both). */
static int32_t each_item(const char *json, int len, void (*add)(const char *, const char *, void *), void *ctx)
{
    char fmt[32] = "";
    int32_t given = 0;
    mjson_get_string(json, len, "$.format", fmt, (int)sizeof fmt);
    if (strcmp(fmt, "openswos-news") != 0)
        return 0;
    for (int32_t i = 0; i < 4096; i++) {
        char q[48], text[256], link[512];
        const char *tok = NULL;
        int toklen = 0;
        snprintf(q, sizeof q, "$.items[%d]", (int)i);
        const int kind = mjson_find(json, len, q, &tok, &toklen);
        if (kind == MJSON_TOK_INVALID)
            break;                              /* (no more items) */
        snprintf(q, sizeof q, "$.items[%d].text", (int)i);
        if (kind != MJSON_TOK_OBJECT || mjson_get_string(json, len, q, text, (int)sizeof text) < 0) {
            fprintf(stderr, "[ticker] news item %d skipped (not readable)\n", (int)i);
            continue;
        }
        if (!text[0])
            continue;
        snprintf(q, sizeof q, "$.items[%d].link", (int)i);
        if (mjson_get_string(json, len, q, link, (int)sizeof link) < 0)
            link[0] = 0;
        add(text, link, ctx);
        given++;
    }
    return given;
}

int32_t UnitedTicker_News(void (*add)(const char *text, const char *link, void *ctx), void *ctx)
{
    uint32_t size = 0;
    int32_t given = 0;
    char *json = (char *)ModApi_LoadFile(SLUG, "news.json", &size);
    if (json) {
        /* (a web page kept as news, from before keep_feed refused one: the mod's own instead) */
        if (!strstr(json, "\"items\": [\n  { \"text\": \"<"))
            given = each_item(json, (int)size, add, ctx);
        free(json);
    }
    if (!given) {
        char path[1200];
        const char *dir = ModApi_ModDir(SLUG);
        FILE *f;
        snprintf(path, sizeof path, "%s/data_json/ticker/news.json", dir ? dir : ".");
        f = fopen(path, "rb");
        if (f) {
            static char buf[65536];
            const size_t n = fread(buf, 1, sizeof buf - 1, f);
            fclose(f);
            buf[n] = 0;
            given = each_item(buf, (int)n, add, ctx);
        }
    }
    return given;
}

static void keep_item(const char *text, const char *link, void *ctx)
{
    (void)link;
    (void)ctx;
    if (s_count >= kMaxItems || !text[0])
        return;
    snprintf(s_text[s_count], kTextLen, "%s", text);
    for (char *c = s_text[s_count]; *c; c++)    /* (the menu fonts are capitals) */
        if (*c >= 'a' && *c <= 'z')
            *c = (char)(*c - 32);
    s_count++;
}

/* ---- the feed ---- */
#define FEED_URL "https://swos.swosunited.com/swos2020/tips.txt"

static int32_t s_feed;                  /* 0 not asked, 1 asking, 2 done (or given up) */
static uint32_t s_feedTicket;

static void json_string(char *out, size_t cap, size_t *len, const char *in, size_t n)
{
    for (size_t i = 0; i < n && *len + 8 < cap; i++) {
        const unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\\') {
            out[(*len)++] = '\\';
            out[(*len)++] = (char)c;
        } else if (c >= 0x20 && c < 0x7F) {
            out[(*len)++] = (char)c;
        }                               /* (control and non-ASCII bytes: the menu font has none) */
    }
}

/* tips.txt -> openswos-news JSON in the save folder; 1 when it held any item. */
static int32_t keep_feed(const char *body, uint32_t length)
{
    static char json[65536];
    size_t len = 0;
    int32_t items = 0;
    const char *p = body, *end = body + length;
    /* A web page is no news: a server that answers every address with its front page (status 200)
     * had its page's lines gliding through the ticker. tips.txt is plain lines. */
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
        p++;
    if (p < end && *p == '<')
        return 0;
    p = body;
    len += (size_t)snprintf(json, sizeof json,
                            "{\n \"format\": \"openswos-news\",\n \"version\": 1,\n"
                            " \"source\": \"%s\",\n \"items\": [", FEED_URL);
    while (p < end && items < kMaxItems) {
        const char *text = p, *textEnd, *link, *linkEnd;
        while (p < end && *p != '\n') p++;
        textEnd = p;
        if (p < end) p++;
        link = p;
        while (p < end && *p != '\n') p++;
        linkEnd = p;
        if (p < end) p++;
        while (textEnd > text && (textEnd[-1] == '\r' || textEnd[-1] == ' ')) textEnd--;
        while (linkEnd > link && (linkEnd[-1] == '\r' || linkEnd[-1] == ' ')) linkEnd--;
        if (textEnd == text)
            continue;
        if (len + 64 + (size_t)(textEnd - text) + (size_t)(linkEnd - link) * 2 >= sizeof json)
            break;
        len += (size_t)snprintf(json + len, sizeof json - len, "%s\n  { \"text\": \"",
                                items ? "," : "");
        json_string(json, sizeof json, &len, text, (size_t)(textEnd - text));
        len += (size_t)snprintf(json + len, sizeof json - len, "\", \"link\": \"");
        json_string(json, sizeof json, &len, link, (size_t)(linkEnd - link));
        len += (size_t)snprintf(json + len, sizeof json - len, "\" }");
        items++;
    }
    len += (size_t)snprintf(json + len, sizeof json - len, "\n ]\n}\n");
    if (!items || len >= sizeof json)
        return 0;
    return ModApi_SaveFile(SLUG, "news.json", json, (uint32_t)len) == 0;
}

/* Each menu frame until it is done: ask once (the one request slot may be busy -- a league
 * screen's: ask again next frame), then take the answer. */
static void feed_step(void)
{
#ifndef SWOS_HTTPS
    s_feed = 2;                         /* (no HTTPS client in this build -- the web's: the
                                         * news kept before, else the mod's own) */
#else
    HttpsReply reply;
    if (s_feed == 0) {
        if (Https_StartAsync(FEED_URL, NULL, &s_feedTicket) == 0)
            s_feed = 1;
        return;
    }
    if (s_feed != 1 || !Https_TakeAsync(s_feedTicket, &reply))
        return;
    s_feed = 2;
    if (reply.status == 200 && reply.body && keep_feed(reply.body, reply.length)) {
        s_loaded = 0;                   /* read again, the news just kept */
        s_count = 0;
        s_item = -1;
        fprintf(stderr, "[ticker] the news from %s kept\n", FEED_URL);
    } else {
        fprintf(stderr, "[ticker] %s: no news (status %d), the ones kept before stay\n",
                FEED_URL, (int)reply.status);
    }
    Https_Free(&reply);
#endif
}

static void load(void)
{
    s_loaded = 1;
    UnitedTicker_News(keep_item, NULL);
    s_seed ^= ModApi_Ticks();
    fprintf(stderr, "[ticker] %d news items\n", (int)s_count);
}

/* ---- the line, gliding ----
 * The text is made into a picture once an item (ModApi_TextImage: the game's own font) and drawn
 * over the box through gfx.h each frame the window shows, clipped to the box to the pixel. It moves
 * as SWOS 2020's did (showNewsStr: ox-- a frame): the same whole number of the WINDOW's pixels every
 * frame shown -- the number nearest its pace at the rate the frames come, chosen once an item. Its
 * place from the clock instead (until 2026-11-28) gave steps of unequal size, frame to frame: the
 * frames do not come at even times, and the picture's pixels are drawn unsmoothed -- it shimmered.
 * The menu frame keeps the box painted back (the line is not in the frame). */
static GfxTexture *s_tex;
static int32_t     s_texW, s_texH, s_texItem = -1;
static uint32_t    s_start, s_seenAt;
static float       s_off;              /* how far the line has come, in the picture's pixels */
static float       s_step;             /* ... a frame shown (0: to be chosen, at the item's first) */
static int32_t     s_every = 1;        /* ... every this many frames (a window not bigger than the picture) */
static int32_t     s_frames;           /* the frames since the last step */
static uint32_t    s_frameAt;          /* the last frame shown */
static float       s_frameMs = 20.0f;  /* the frames' time apart, averaged */
static int32_t     s_bx, s_by, s_bw, s_bh;

static int32_t px_per_sec(void)
{
    const char *speed = ModApi_Setting(SLUG, "speed", "slow");     /* (slow: SWOS 2020's pace, the default) */
    return !strcmp(speed, "normal") ? 50 : !strcmp(speed, "fast") ? 90 : 30;
}

/* Each menu frame: the news, the item's picture when it changes, the box painted back. */
static void ticker_menu_drawn(void)
{
    static uint8_t rgba[kTextLen * 16 * 12 * 4];
    const int32_t entry = ModApi_MenuTickerEntry();
    const uint32_t now = ModApi_Ticks();
    if (s_feed == 1)        /* (the answer taken on whatever menu the player has got to: the one */
        feed_step();        /*  request slot is everybody's, the log-in's too) */
    if (entry < 0)
        return;
    if (s_feed == 0)
        feed_step();
    if (!s_loaded)
        load();
    if (!s_count)
        return;
    if (!strcmp(ModApi_Setting(SLUG, "speed", "slow"), "off")) {
        s_seenAt = 0;       /* (no line: ticker_frame_drawn) */
        return;
    }
    ModApi_MenuEntryRect(entry, &s_bx, &s_by, &s_bw, &s_bh);
    if (s_bw <= 0 || s_bh <= 0)
        return;
    MenuSystem_LogEntryRect(CalcMenuEntryAddress((uint16_t)entry));   /* (its box, for the menu editor) */
    if (s_item < 0 || (s_tex && s_off > (float)(s_bw + s_texW))) {
        s_item = (int32_t)(next_random() % (uint32_t)s_count);     /* the first, or the last gone off */
        s_start = now;
        s_off = 0.0f;
        s_step = 0.0f;
    }
    /* The line's picture takes the palette's colours as they are when it is made -- made while the
     * menu fades in, it kept the faded ones (black text, till the next item). Made again when the
     * menu's colours change (a fade, the PC look's), the line where it is. */
    static uint32_t palSeen;
    uint32_t pal = 2166136261u;
    for (int i = 0; i < 16; i++) {
        uint8_t r, g, b;
        ModApi_PaletteColour((uint8_t)i, &r, &g, &b);
        pal = (pal ^ ((uint32_t)r << 16 | (uint32_t)g << 8 | b)) * 16777619u;
    }
    const int32_t newItem = s_texItem != s_item;
    if (newItem || pal != palSeen) {
        palSeen = pal;
        int32_t w = 0, h = 0;
        if (ModApi_TextImage(s_text[s_item], 1, 2, rgba, (int32_t)sizeof rgba, &w, &h)) {
            if (!s_tex || w != s_texW || h != s_texH) {
                if (s_tex)
                    Gfx_DestroyTexture(s_tex);
                s_tex = Gfx_CreateTexture(w, h, 0);
            }
            if (s_tex)
                Gfx_UpdateTexture(s_tex, rgba, w * 4);
            s_texW = w;
            s_texH = h;
        }
        s_texItem = s_item;
        if (newItem) {
            s_start = now;
            s_off = 0.0f;
            s_step = 0.0f;
        }
    }
    ModApi_RestoreMenuBackground(s_bx, s_by, s_bw, s_bh);
    s_seenAt = now ? now : 1;
}

/* Each frame the window shows: the line where it is now, clipped to the box. */
static void ticker_frame_drawn(void)
{
    extern int _menu_draw_x_offset;
    const uint32_t now = ModApi_Ticks();
    if (!s_tex || !s_seenAt || now - s_seenAt > 150 || !ModApi_InMenus())
        return;                             /* (the ticker's menu is not the one shown) */
    {   /* this frame's step: a whole number of the window's pixels, the same all through the item */
        float px = 0, py = 0, pw = 0, ph = 0;
        int32_t sw = 0, sh = 0;
        const uint32_t gap = now - s_frameAt;
        Gfx_PictureRect(&px, &py, &pw, &ph);
        ModApi_ScreenSize(&sw, &sh);
        const float scale = sw > 0 && pw > 0.0f ? pw / (float)sw : 1.0f;    /* window pixels a picture pixel */
        if (s_frameAt && gap > 0 && gap < 100)
            s_frameMs += ((float)gap - s_frameMs) * 0.05f;
        s_frameAt = now;
        if (s_step <= 0.0f) {
            /* One window pixel or more each frame -- or, where one each frame is too fast (a window
             * the picture's size: the Xbox's, where it went three times its pace), one every few
             * frames: the same steps over and over either way. */
            const float perFrame = (float)px_per_sec() * scale * s_frameMs / 1000.0f;
            const int32_t n = perFrame >= 1.0f ? (int32_t)(perFrame + 0.5f) : 1;
            s_every = perFrame >= 1.0f || perFrame <= 0.0f ? 1 : (int32_t)(1.0f / perFrame + 0.5f);
            s_step = (float)(n < 1 ? 1 : n) / scale;
            s_frames = 0;
        }
        if (gap < 100 && ++s_frames >= s_every) {   /* (come back to after another screen: from where it was) */
            s_off += s_step;
            s_frames = 0;
        }
    }
    const float offset = s_off;
    const float boxL = (float)(s_bx + _menu_draw_x_offset), boxR = boxL + (float)s_bw;
    float x0 = boxR - offset, x1 = x0 + (float)s_texW;
    float u0 = 0.0f, u1 = 1.0f;
    const float y0 = (float)(s_by + (s_bh - 6) / 2 - 2), y1 = y0 + (float)s_texH;
    if (x1 <= boxL || x0 >= boxR)
        return;
    if (x0 < boxL) { u0 = (boxL - x0) / (float)s_texW; x0 = boxL; }
    if (x1 > boxR) { u1 = 1.0f - (x1 - boxR) / (float)s_texW; x1 = boxR; }
    {
        extern SDL_Color Platform_MenuFadeTint(void);
        const SDL_Color tint = Platform_MenuFadeTint();
        GfxVertex v[6];
        const float px[6] = { x0, x1, x0, x1, x1, x0 }, py[6] = { y0, y0, y1, y0, y1, y1 };
        const float tu[6] = { u0, u1, u0, u1, u1, u0 }, tv[6] = { 0, 0, 1, 0, 1, 1 };
        for (int i = 0; i < 6; i++) {
            memset(&v[i], 0, sizeof v[i]);
            v[i].position.x = px[i];
            v[i].position.y = py[i];
            v[i].color = tint;          /* (with the menus' fade) */
            v[i].tex_coord.x = tu[i];
            v[i].tex_coord.y = tv[i];
        }
        Gfx_SetSpace(GFX_SPACE_PICTURE);
        Gfx_SetBlend(GFX_BLEND_ALPHA);
        Gfx_Geometry(s_tex, v, 6, NULL, 0);
    }
}

const ModDef ModDef_unitedTicker = {
    .slug       = SLUG,
    .menuDrawn  = ticker_menu_drawn,
    .frameDrawn = ticker_frame_drawn,
};

#endif /* SWOS_SDL_BUILD */
