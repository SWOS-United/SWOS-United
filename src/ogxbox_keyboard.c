/*
 * ogxbox_keyboard.c - a USB keyboard on the original Xbox (Makefile.ogxbox only).
 *
 * nxdk's SDL has no keyboard: its Xbox video driver has no event source and its USB stack only
 * binds the pads (XID). The stack's HID class driver (libusbohci src_hid, NXDK_USB_ENABLE_HID)
 * binds a keyboard plugged in through a USB adapter; it is asked for the boot protocol -- eight
 * bytes a report: the modifier bits, then up to six keys held, each a USB usage, which is what
 * SDL's scancodes are -- and every report becomes SDL key events, plus SDL_TEXTINPUT for what
 * the keys type, as a desktop's keyboard gives them: the game's text fields and keys work as on
 * a PC.
 *
 * The reports arrive in the USB stack's interrupt-time callback, where SDL's event queue (it
 * takes a mutex) must not be touched: they go into a small ring, OgxKbd_Pump turns them into
 * events on the game's thread.
 *
 * The layout follows the dashboard's language: German QWERTZ, otherwise US.
 */
#ifdef SWOS_OGXBOX_BUILD

#include <SDL.h>
#include <string.h>
#include <stdio.h>
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>
#include <usbh_lib.h>
#include <usbh_hid.h>

enum { kRing = 32, kReport = 8, kRepeatDelay = 400, kRepeatEvery = 40 };

static volatile LONG s_head, s_tail;            /* written by the callback / by the pump */
static uint8_t       s_ring[kRing][kReport];
static uint8_t       s_last[kReport];           /* the report the pump last turned into events */
static int           s_german;
static SDL_Scancode  s_repeatKey;               /* the last key pressed, while held */
static Uint32        s_repeatAt;

static void report_in(HID_DEV_T *hdev, uint16_t ep, int status, uint8_t *data, uint32_t len)
{
    (void)hdev; (void)ep;
    if (status < 0 || len < 3)
        return;
    LONG h = s_head, next = (h + 1) % kRing;
    if (next == s_tail)
        return;                                 /* (full: the pump is behind; the next report has the state) */
    memset(s_ring[h], 0, kReport);
    memcpy(s_ring[h], data, len < kReport ? len : kReport);
    s_head = next;
}

static void connected(HID_DEV_T *hdev, int param)
{
    (void)param;
    if (hdev->bSubClassCode != 1 || hdev->bProtocolCode != 1)
        return;                                 /* (a boot keyboard only: not a mouse, not a pad) */
    usbh_hid_set_protocol(hdev, 0);             /* the boot protocol: the 8-byte report */
    int r = usbh_hid_start_int_read(hdev, 0, report_in);
    fprintf(stderr, "[ogxbox-kbd] keyboard %04x:%04x %s\n", hdev->idVendor, hdev->idProduct,
            r == 0 ? "ready" : "did not start");
}

static void disconnected(HID_DEV_T *hdev, int param)
{
    (void)hdev; (void)param;
    fprintf(stderr, "[ogxbox-kbd] keyboard gone\n");
}

/* Before SDL's joystick init: a driver has to be registered before the USB stack enumerates
 * (SDL's own init then finds the stack up: usbh_core_init runs once). */
void OgxKbd_Init(void)
{
    ULONG type, lang = 0, got = 0;
    usbh_core_init();
    usbh_hid_init();
    usbh_install_hid_conn_callback(connected, disconnected);
    if (NT_SUCCESS(ExQueryNonVolatileSetting(XC_LANGUAGE, &type, &lang, sizeof lang, &got)))
        s_german = lang == 3;                   /* XC_LANGUAGE_GERMAN */
    fprintf(stderr, "[ogxbox-kbd] USB keyboards: %s layout\n", s_german ? "German" : "US");
}

/* ---- what a key types ---------------------------------------------------------------- */

/* US: usages 0x04..0x38 -- letters, digits, then Enter Esc Backspace Tab Space - = [ ] \ # ; ' ` , . / */
static const char kUs[]      = "abcdefghijklmnopqrstuvwxyz1234567890\0\0\0\0 -=[]\\\;'`,./";
static const char kUsShift[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\0\0\0\0 _+{}||:\"~<>?";
/* German QWERTZ, same usages (y and z swapped; umlauts and sharp s as the game's fonts lack them) */
static const char kDe[]      = "abcdefghijklmnopqrstuvwxzy1234567890\0\0\0\0 s'u+##oa^,.-";
static const char kDeShift[] = "ABCDEFGHIJKLMNOPQRSTUVWXZY!\"#$%&/()=\0\0\0\0 ?`U*''OA`;:_";

static char typed(SDL_Scancode sc, int shift, int altgr)
{
    if (s_german && altgr) {
        switch (sc) {
        case SDL_SCANCODE_Q: return '@';
        case SDL_SCANCODE_7: return '{';
        case SDL_SCANCODE_8: return '[';
        case SDL_SCANCODE_9: return ']';
        case SDL_SCANCODE_0: return '}';
        case SDL_SCANCODE_RIGHTBRACKET: return '~';
        case SDL_SCANCODE_MINUS: return '\\';
        default: return 0;
        }
    }
    if (s_german && sc == SDL_SCANCODE_NONUSBACKSLASH)
        return shift ? '>' : '<';
    if (sc < SDL_SCANCODE_A || sc > SDL_SCANCODE_SLASH)
        return 0;
    const char *t = s_german ? (shift ? kDeShift : kDe) : (shift ? kUsShift : kUs);
    return t[sc - SDL_SCANCODE_A];
}

static void key_event(SDL_Scancode sc, int down, Uint16 mod)
{
    SDL_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    ev.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    ev.key.timestamp = SDL_GetTicks();
    ev.key.keysym.scancode = sc;
    ev.key.keysym.sym = SDL_GetKeyFromScancode(sc);
    if (s_german && (sc == SDL_SCANCODE_Y || sc == SDL_SCANCODE_Z))
        ev.key.keysym.sym = sc == SDL_SCANCODE_Y ? SDLK_z : SDLK_y;
    ev.key.keysym.mod = mod;
    SDL_PushEvent(&ev);
}

static void text_event(SDL_Scancode sc, Uint8 mods)
{
    const int shift = (mods & 0x22) != 0, altgr = (mods & 0x40) != 0, ctrl = (mods & 0x11) != 0;
    char c = ctrl ? 0 : typed(sc, shift, altgr);
    if (!c)
        return;
    SDL_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = SDL_TEXTINPUT;
    ev.text.timestamp = SDL_GetTicks();
    ev.text.text[0] = c;
    SDL_PushEvent(&ev);
}

static Uint16 sdl_mod(Uint8 m)
{
    Uint16 r = 0;
    if (m & 0x01) r |= KMOD_LCTRL;
    if (m & 0x02) r |= KMOD_LSHIFT;
    if (m & 0x04) r |= KMOD_LALT;
    if (m & 0x10) r |= KMOD_RCTRL;
    if (m & 0x20) r |= KMOD_RSHIFT;
    if (m & 0x40) r |= KMOD_RALT;
    return r;
}

static int held_in(const uint8_t *rep, uint8_t key)
{
    for (int i = 2; i < kReport; i++)
        if (rep[i] == key)
            return 1;
    return 0;
}

/* The game's thread, before it reads SDL's events (platform_sdl.c). */
void OgxKbd_Pump(void)
{
    static const SDL_Scancode kModKeys[8] = { SDL_SCANCODE_LCTRL, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_LALT,
        SDL_SCANCODE_LGUI, SDL_SCANCODE_RCTRL, SDL_SCANCODE_RSHIFT, SDL_SCANCODE_RALT, SDL_SCANCODE_RGUI };
    while (s_tail != s_head) {
        const uint8_t *rep = s_ring[s_tail];
        if (rep[2] == 1) {                      /* (ErrorRollOver: too many keys -- keep the last state) */
            s_tail = (s_tail + 1) % kRing;
            continue;
        }
        const Uint8 mods = rep[0], was = s_last[0];
        for (int b = 0; b < 8; b++)
            if ((mods ^ was) & (1 << b))
                key_event(kModKeys[b], (mods >> b) & 1, sdl_mod(mods));
        for (int i = 2; i < kReport; i++)
            if (s_last[i] > 3 && !held_in(rep, s_last[i])) {
                key_event((SDL_Scancode)s_last[i], 0, sdl_mod(mods));
                if (s_repeatKey == (SDL_Scancode)s_last[i])
                    s_repeatKey = SDL_SCANCODE_UNKNOWN;
            }
        for (int i = 2; i < kReport; i++)
            if (rep[i] > 3 && !held_in(s_last, rep[i])) {
                key_event((SDL_Scancode)rep[i], 1, sdl_mod(mods));
                text_event((SDL_Scancode)rep[i], mods);
                s_repeatKey = (SDL_Scancode)rep[i];
                s_repeatAt = SDL_GetTicks() + kRepeatDelay;
            }
        memcpy(s_last, rep, kReport);
        s_tail = (s_tail + 1) % kRing;
    }
    /* a held key repeats, as a desktop's does (BACKSPACE through a name) */
    if (s_repeatKey && (Sint32)(SDL_GetTicks() - s_repeatAt) >= 0) {
        SDL_Event ev;
        memset(&ev, 0, sizeof ev);
        ev.type = SDL_KEYDOWN;
        ev.key.state = SDL_PRESSED;
        ev.key.repeat = 1;
        ev.key.timestamp = SDL_GetTicks();
        ev.key.keysym.scancode = s_repeatKey;
        ev.key.keysym.sym = SDL_GetKeyFromScancode(s_repeatKey);
        ev.key.keysym.mod = sdl_mod(s_last[0]);
        SDL_PushEvent(&ev);
        text_event(s_repeatKey, s_last[0]);
        s_repeatAt = SDL_GetTicks() + kRepeatEvery;
    }
}

#endif /* SWOS_OGXBOX_BUILD */
