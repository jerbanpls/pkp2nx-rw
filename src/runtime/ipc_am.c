/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* am, the applet manager: library applets (their Switch 2 IDs, the keyboard's
   settings), the messages and modes the game is told, its language and its
   save data sizes. */

#include "ipc_priv.h"

#define LU(x) ((unsigned long)(x))

/* --- library applets: IDs -------------------------------------------------- */

/* The Switch 2 SDK names the Switch 1 library applets by new IDs: 0x01000000
   plus the Switch 1 ID, and 0x01020011 for the keyboard (which must be created
   as 0x11: as 0x01020011 it starts, but ends with 2128-0035 and the SDK
   aborts). Only IDs whose creator in that SDK is known to want the Switch 1
   applet are changed: 0x0A to 0x1A, and the user selector's newer modes 0x22
   and 0x50 to 0x52. The arguments of these applets have the Switch 1 layout,
   the keyboard's apart (below). */
#define SWKBD_S2 0x01020011u
#define SWKBD_S1 0x11u

static bool newer_selector(uint32_t id)
{
    return id == 0x22u || (id >= 0x50u && id <= 0x52u);
}

static uint32_t applet_s1(uint32_t id)
{
    if (id == SWKBD_S2) {
        return SWKBD_S1;
    }
    const uint32_t low = id & 0xFFu;
    const bool known = (low >= 0x0Au && low <= 0x1Au) || newer_selector(low);
    return id >> 8 == 0x010000u && known ? low : id;
}

static const char *applet_name(uint32_t id)
{
    static const char *const k_from_0a[] = {
        "account auth", "amiibo",      "controller",  "data erase", "error",   "network",
        "user select",  "keyboard",    "Mii editor",  "web",        "shop",    "photo viewer",
        "settings",     "offline web", "login share", "web auth",   "My Page"};
    const uint32_t s1 = applet_s1(id);
    if (newer_selector(s1)) {
        return "user select (newer mode)";
    }
    return s1 - 0x0Au < O2N_ARRAY_SIZE(k_from_0a) ? k_from_0a[s1 - 0x0Au] : "unknown";
}

/* --- library applets: the log ---------------------------------------------- */

/* Every applet the game starts is logged with its arguments and its result,
   whatever the trace setting: when one fails the SDK aborts, and the log must
   say which it was and what it was given. */
#define APPLET_LINES 96u
#define APPLET_BYTES 64u /* of each storage access */

static uint32_t g_applet_lines;
static uint32_t g_applet; /* the one created last */

static bool applet_line(void)
{
    return ipc_few(&g_applet_lines, APPLET_LINES);
}

static void result_text(uint32_t rc, char out[32])
{
    if (rc) { /* 0x..., 2<module>-<description> as the console shows it */
        o2n_snprintf(out, 32, "0x%x, 2%03u-%04u", rc, rc & 0x1FFu, rc >> 9 & 0x1FFFu);
    } else {
        o2n_strlcpy(out, "success", 32);
    }
}

static void log_storage(const O2nIpcCall *c, const char *what)
{
    if (!applet_line()) {
        return;
    }
    const uint32_t n = c->buf_size < APPLET_BYTES ? (uint32_t)c->buf_size : APPLET_BYTES;
    const bool shown = n && ipc_can_read(c->buf_addr, n);
    char hex[APPLET_BYTES / 4 * 9 + 1];
    if (shown) {
        const uint8_t *b = (const uint8_t *)(uintptr_t)c->buf_addr;
        for (uint32_t k = 0, at = 0; k < n; k++) {
            at += (uint32_t)o2n_snprintf(hex + at, sizeof(hex) - at, "%s%02x",
                                         k && k % 4 == 0 ? " " : "", b[k]);
        }
    }
    O2N_INFO("applet 0x%x: storage %s at +0x%lx, 0x%lx bytes%s%s", g_applet, what,
             LU(c->buf_off), LU(c->buf_size), shown ? ": " : "",
             shown ? hex : n ? " (not readable here)" : "");
}

/* --- the keyboard's settings ----------------------------------------------- */

/* nn::swkbd::ShowKeyboard hands the applet one 0x530-byte storage. Up to
   0x3aa its layout is the Switch 1 one; behind it the Switch 2 SDK has the
   fields elsewhere:
     field                        Switch 2   Switch 1
     new line allowed (u8)        0x1b       0x3bc
     UTF-8 output (u8)            0x3aa      0x3bd
     blurred background (u8)      0x3ab      0x3be
     initial text offset, length  0x3bc      0x3c0
     user dictionary offset, n    0x3c4      0x3c8
     text check (u8)              0x48d      0x3d0
     text grouping (8 x u32)      0x490      0x3d4
     cancel button disabled (u8)  0x48e      0x4b5
     trigger (u8)                 0x48f      0x4c3
   A Switch 1 keyboard given the Switch 2 layout answers in UTF-16 and the game
   keeps one letter. All fields move but the user dictionary, the customized
   dictionary (0x3f4, its count at 0x4b4) and the text check: those stay off,
   as the format of their entries on a Switch 2 is not known. The bytes 0x48c
   to 0x4b3 stay as they are: the SDK reads its dictionary count at 0x48c again
   after this storage was sent. */
bool o2n_ipc_kbd_config_fix(uint8_t *cfg, uint64_t size, O2nKbdFix *f)
{
    if (size != O2N_KBD_GEN2_SIZE) {
        return false;
    }
    *f = (O2nKbdFix){.newline = cfg[0x1b],
                     .utf8 = cfg[0x3aa],
                     .blur = cfg[0x3ab],
                     .text_off = o2n_rd32(cfg + 0x3bc),
                     .text_len = o2n_rd32(cfg + 0x3c0),
                     .dict_entries = o2n_rd32(cfg + 0x3c8),
                     .text_check = cfg[0x48d]};
    const uint8_t no_cancel = cfg[0x48e], trigger = cfg[0x48f];
    uint8_t grouping[0x20];
    o2n_memcpy(grouping, cfg + 0x490, sizeof(grouping));

    o2n_memset(cfg + 0x3bc, 0, 0x3d4 - 0x3bc);
    cfg[0x3bc] = f->newline;
    cfg[0x3bd] = f->utf8;
    cfg[0x3be] = f->blur;
    o2n_wr32(cfg + 0x3c0, f->text_off);
    o2n_wr32(cfg + 0x3c4, f->text_len);
    o2n_memcpy(cfg + 0x3d4, grouping, sizeof(grouping));
    o2n_memset(cfg + 0x4b4, 0, 0x4c4 - 0x4b4);
    cfg[0x4b5] = no_cancel;
    cfg[0x4c3] = trigger;
    return true;
}

/* The keyboard's settings are changed in the game's buffer, before am reads
   them: it is a copy the SDK made for this call. */
static void fix_keyboard(const O2nIpcCall *c)
{
    if (g_applet != SWKBD_S2 || c->buf_off || c->buf_size != O2N_KBD_GEN2_SIZE) {
        return;
    }
    if (!ipc_can_write(c->buf_addr, c->buf_size)) {
        if (applet_line()) {
            O2N_ERR("applet 0x%x: the keyboard configuration is not writable here; sent in the "
                    "Switch 2 layout (the text comes back as UTF-16)",
                    g_applet);
        }
        return;
    }
    O2nKbdFix f;
    o2n_ipc_kbd_config_fix((uint8_t *)(uintptr_t)c->buf_addr, c->buf_size, &f);
    if (applet_line()) {
        O2N_INFO("applet 0x%x: keyboard configuration from the Switch 2 layout: UTF-8 output %u, "
                 "new line %u, blurred background %u, initial text at 0x%x length %u, text "
                 "grouping, cancel button, trigger moved to their Switch 1 places%s%s",
                 g_applet, f.utf8, f.newline, f.blur, f.text_off, f.text_len,
                 f.dict_entries ? "; the user dictionary is left off" : "",
                 f.text_check ? "; the text check is left off" : "");
    }
}

/* --- library applets: requests --------------------------------------------- */

static void creator_begin(uint32_t cmd, const uint8_t *arg, size_t n)
{
    if ((cmd == 0 || cmd == 3) && n >= 8) { /* CreateLibraryApplet, ...Ex */
        const uint32_t id = o2n_rd32(arg);
        __atomic_store_n(&g_applet, id, __ATOMIC_RELAXED);
        if (applet_line()) {
            O2N_INFO("applet: the game creates library applet 0x%x (%s), mode %u "
                     "(ILibraryAppletCreator %u)",
                     id, applet_name(id), o2n_rd32(arg + 4), cmd);
        }
        if (id > 0xFF && applet_s1(id) == id) {
            O2N_ERR("applet: 0x%x is not a Switch 1 applet ID and its Switch 1 ID is not "
                    "known; sent unchanged",
                    id);
        }
    } else if ((cmd == 10 || cmd == 12) && n >= 8 && applet_line()) {
        O2N_INFO("applet 0x%x: a storage of 0x%lx bytes (ILibraryAppletCreator %u)", g_applet,
                 LU(o2n_rd64(arg)), cmd);
    } else if (cmd == 11 && n >= 16 && applet_line()) {
        O2N_INFO("applet 0x%x: a transfer memory storage of 0x%lx bytes, writable %u", g_applet,
                 LU(o2n_rd64(arg + 8)), arg[0]);
    }
}

/* ILibraryAppletAccessor's commands that make a log line: when sent, and when
   answered (always, or if they failed). */
static const struct {
    uint32_t cmd;
    const char *sent, *answered;
    bool always;
} k_accessor[] = {
    {10, "Start", "Start", false},
    {20, "RequestExit", NULL, false},
    {25, "Terminate", NULL, false},
    {30, NULL, "GetResult (how the applet ended)", true},
    {100, "PushInData", NULL, false},
    {101, NULL, "PopOutData", false},
    {103, "PushInteractiveInData", NULL, false},
    {104, NULL, "PopInteractiveOutData", false},
};

static void accessor_begin(const O2nIpcCall *c)
{
    for (unsigned k = 0; k < O2N_ARRAY_SIZE(k_accessor); k++) {
        if (k_accessor[k].cmd != c->req.cmd || !k_accessor[k].sent || !applet_line()) {
            continue;
        }
        if (c->req.num_in_objects) {
            O2N_INFO("applet 0x%x: %s (storage object %u)", g_applet, k_accessor[k].sent,
                     c->req.in_objects[0]);
        } else {
            O2N_INFO("applet 0x%x: %s", g_applet, k_accessor[k].sent);
        }
    }
}

static void first_buffer(void *ctx, uint64_t addr, uint64_t size)
{
    O2nIpcCall *c = ctx;
    if (!c->buf_size) {
        c->buf_addr = addr;
        c->buf_size = size;
    }
}

void ipc_am_begin(O2nIpcCall *c, const void *msg, size_t cap)
{
    const uint8_t *arg = c->req.payload;
    const size_t n = c->req.payload_size;
    if (!ipc_is_command(c) || !arg) {
        return;
    }
    if (c->iface == O2N_IF_AM_APPLET_CREATOR) {
        creator_begin(c->req.cmd, arg, n);
    } else if (c->iface == O2N_IF_AM_LA_ACCESSOR) {
        accessor_begin(c);
    } else if (c->iface == O2N_IF_AM_STORAGE_ACCESSOR && n >= 8 &&
               (c->req.cmd == 10 || c->req.cmd == 11)) { /* Write, Read (an offset) */
        c->buf_off = o2n_rd64(arg);
        o2n_ipc_buffers(msg, cap, first_buffer, c);
        if (c->req.cmd == 10) {
            fix_keyboard(c);
            log_storage(c, "write");
        }
    }
}

static void applet_end(const O2nIpcCall *c, uint32_t result)
{
    char text[32];
    if (c->iface == O2N_IF_AM_APPLET_CREATOR) {
        if ((c->req.cmd == 0 || c->req.cmd == 3) && applet_line()) {
            result_text(result, text);
            O2N_INFO("applet 0x%x: created: %s", g_applet, text);
        }
    } else if (c->iface == O2N_IF_AM_LA_ACCESSOR) {
        for (unsigned k = 0; k < O2N_ARRAY_SIZE(k_accessor); k++) {
            if (k_accessor[k].cmd == c->req.cmd && k_accessor[k].answered &&
                (k_accessor[k].always || result) && applet_line()) {
                result_text(result, text);
                O2N_INFO("applet 0x%x: %s: %s", g_applet, k_accessor[k].answered, text);
            }
        }
    } else if (c->iface == O2N_IF_AM_STORAGE_ACCESSOR && c->req.cmd == 11 && !result) {
        log_storage(c, "read");
    }
}

/* --- Switch 2 requests with a Switch 1 form -------------------------------- */

/* The caller has checked that this is a command on a followed object. */
void ipc_am_translate(O2nIpcCall *c, void *msg, size_t cap)
{
    static uint32_t told;
    static uint64_t applets_told; /* bit per Switch 1 ID; 0x50 to 0x52 are bits 0x30 to 0x32 */
    const uint32_t cmd = c->req.cmd;
    O2nIpcMsg m;
    if (c->iface == O2N_IF_AM_SERVICE && cmd == 10) {
        /* OpenApplicationProxy2 has one more word, 0, before the arguments of
           command 0, which takes the longer block. */
        if (!ipc_args(msg, cap, &m, 0)) {
            return;
        }
        o2n_wr32(ipc_payload(msg, &m) - 8, 0);
        c->sent_as = 0;
        if (ipc_once(&told, 1)) {
            O2N_INFO("ipc %s %s: Switch 2 OpenApplicationProxy2 (command 10) sent as Switch 1 "
                     "command 0",
                     c->name, o2n_iface_name(c->iface));
        }
    } else if (c->iface == O2N_IF_AM_COMMON_STATE && cmd == 66) {
        /* SetCpuBoostMode. The Switch 2 SDK's FastLoad (boost the CPU) is 2,
           which Switch 1 firmware refuses (128-506) and the SDK then aborts;
           the Switch 1 FastLoad is 1. */
        if (!ipc_args(msg, cap, &m, 4) || o2n_rd32(m.payload) != 2) {
            return;
        }
        o2n_wr32(ipc_payload(msg, &m), 1);
        c->arg_changed = true;
        if (ipc_once(&told, 2)) {
            O2N_INFO("ipc %s %s 66: Switch 2 SetCpuBoostMode FastLoad 0x2 sent as Switch 1 0x1",
                     c->name, o2n_iface_name(c->iface));
        }
    } else if (c->iface == O2N_IF_AM_APPLET_CREATOR && (cmd == 0 || cmd == 3)) {
        if (!ipc_args(msg, cap, &m, 4)) {
            return;
        }
        const uint32_t id = o2n_rd32(m.payload), to = applet_s1(id);
        if (to == id) {
            return;
        }
        o2n_wr32(ipc_payload(msg, &m), to);
        c->arg_changed = true;
        const uint64_t bit = 1ull << (to >= 0x50u ? to - 0x20u : to);
        if (!(__atomic_fetch_or(&applets_told, bit, __ATOMIC_RELAXED) & bit)) {
            O2N_INFO("ipc %s %s %u: Switch 2 library applet ID 0x%x sent as Switch 1 0x%x",
                     c->name, o2n_iface_name(c->iface), cmd, id, to);
        }
    }
}

/* --- IGraphicsScalingParametersFunctions ----------------------------------- */

/* A Switch 2 interface, answered here. The commands' names are those of the
   SDK functions that send them (nn::oe). False: not one of these. */
bool ipc_am_scaling(const O2nIpcCall *c, uint32_t cmd, const O2nIpcMsg *m, uint8_t *out,
                    uint32_t *size)
{
    if (cmd == 1050 && m->payload_size >= 1) {
        if (ipc_first(c->iface, cmd, 4)) {
            O2N_INFO("ipc %s IGraphicsScalingParametersFunctions 1050 "
                     "SetGraphicsScaleChangedNotificationEnabled(%u): done; the runtime's "
                     "graphics scale never changes, so the notification is never due",
                     c->name, m->payload[0] & 1u);
        }
        return true;
    }
    if (cmd == 10) {
        /* The SDK takes 10, 20 or 30 in the first word (scale 0, 1, 2) and
           aborts on anything else. The meaning of the other two is not known. */
        o2n_memset(out, 0, 12);
        o2n_wr32(out, 10);
        *size = 12;
        if (ipc_first(c->iface, cmd, 4)) {
            O2N_INFO("ipc %s IGraphicsScalingParametersFunctions 10 GetGraphicsScalingParameters: "
                     "reporting scale 10, the lowest the SDK accepts (a runtime choice); the "
                     "other 8 bytes are 0, meaning unknown",
                     c->name);
        }
        return true;
    }
    return false;
}

/* --- language -------------------------------------------------------------- */

static char g_lang[8];     /* game.ini's; empty: none */
static char g_sys_lang[8]; /* the console's own (system_language); empty: off */
static uint32_t g_lang_told;

static void set_lang(char out[8], const char *code)
{
    o2n_memset(out, 0, 8);
    if (code) {
        o2n_strlcpy(out, code, 8);
    }
    g_lang_told = 0;
}

void o2n_ipc_set_language(const char *code)
{
    set_lang(g_lang, code);
}

void o2n_ipc_set_system_language(const char *code)
{
    set_lang(g_sys_lang, code);
}

/* GetDesiredLanguage's answer: 8 bytes of text, padded with zeros. */
static void fix_language(uint8_t *code)
{
    char console[9] = "";
    for (int k = 0; k < 8 && code[k]; k++) {
        console[k] = code[k] >= 0x20 && code[k] < 0x7F ? (char)code[k] : '?';
    }
    const bool own = g_lang[0], sys = !own && g_sys_lang[0] && o2n_strcmp(console, g_sys_lang) != 0;
    if (own || sys) {
        o2n_memcpy(code, own ? g_lang : g_sys_lang, 8);
    }
    if (!ipc_once(&g_lang_told, 1)) {
        return;
    }
    if (own) {
        O2N_INFO("ipc: GetDesiredLanguage: the console answers \"%s\"; the game is told "
                 "\"%s\" (game.ini language)",
                 console, g_lang);
    } else if (sys) {
        O2N_INFO("ipc: GetDesiredLanguage: the console answers \"%s\"; the game is told "
                 "the console's own language \"%s\" (system_language, experimental)",
                 console, g_sys_lang);
    } else {
        O2N_INFO("ipc: GetDesiredLanguage: the console answers \"%s\"", console);
    }
}

/* --- save data sizes ------------------------------------------------------- */

/* A game that grows its save as it fills cannot save any more once the save is
   full and the console refuses to grow it (a limit of 0 in the title's control
   data). So every ExtendSaveData (25) is logged, and GetSaveDataSize (26) and
   GetSaveDataSizeMax (28) whenever the answer changes. */
static void log_save_size(uint32_t cmd, const O2nIpcMsg *resp, uint32_t result)
{
    static uint64_t told[2][2];
    if (cmd == 25) {
        O2N_INFO("save data: the game asks to grow its save (ExtendSaveData): result 0x%x%s",
                 result, result ? " (refused)" : "");
        return;
    }
    if ((cmd != 26 && cmd != 28) || result || !resp || !resp->payload ||
        resp->payload_size < 16) {
        return;
    }
    const bool most = cmd == 28;
    const uint64_t save = o2n_rd64(resp->payload), journal = o2n_rd64(resp->payload + 8);
    if (told[most][0] != save || told[most][1] != journal) {
        told[most][0] = save;
        told[most][1] = journal;
        O2N_INFO("save data: %s %lu KiB, journal %lu KiB (%s)",
                 most ? "the save may grow to" : "the save is", LU(save >> 10), LU(journal >> 10),
                 most ? "GetSaveDataSizeMax" : "GetSaveDataSize");
    }
}

/* IApplicationFunctions' answers. resp: NULL if there is none. */
void ipc_am_reply(const O2nIpcCall *c, void *msg, const O2nIpcMsg *resp, uint32_t result)
{
    if (c->iface != O2N_IF_AM_APP_FUNCS || c->local || !ipc_is_command(c)) {
        return;
    }
    log_save_size(c->req.cmd, resp, result);
    if (c->req.cmd == 21 && resp && !result && resp->payload && resp->payload_size >= 8) {
        fix_language(ipc_payload(msg, resp));
    }
}

/* --- messages, focus and modes --------------------------------------------- */

/* Logged with the uptime, so that a gap in the frame pacing report can be
   matched with HOME, the Capture button, a dock change or an exit request. */
#define AM_LINES 64u

static uint64_t (*g_clock_ms)(void);
static void (*g_focus_hook)(int focus);
static uint32_t g_am_lines;
static int g_focus = -1, g_op_mode = -1, g_perf_mode = -1;

void o2n_ipc_set_clock(uint64_t (*ms)(void))
{
    g_clock_ms = ms;
}

void o2n_ipc_set_focus_hook(void (*fn)(int focus))
{
    g_focus_hook = fn;
}

int o2n_ipc_operation_mode(void)
{
    return __atomic_load_n(&g_op_mode, __ATOMIC_RELAXED);
}

static const char *message_name(uint32_t m)
{
    static const struct {
        uint8_t id;
        const char *name;
    } k_names[] = {
        {4, "exit request"},
        {15, "focus state changed"},
        {16, "resume"},
        {30, "operation mode changed"},
        {31, "performance mode changed"},
        {51, "request to display"},
        {90, "Capture button short press"},
        {92, "screenshot taken"},
        {93, "recording saved"},
    };
    for (unsigned k = 0; k < O2N_ARRAY_SIZE(k_names); k++) {
        if (k_names[k].id == m) {
            return k_names[k].name;
        }
    }
    return "unknown";
}

static const char *focus_name(int f)
{
    return f == 1   ? "in focus"
           : f == 2 ? "out of focus: an applet over the game"
           : f == 3 ? "background: HOME or another applet in front"
                    : "unknown";
}

/* True if the value is new, which it then becomes. */
static bool changed(int *value, int now)
{
    return __atomic_exchange_n(value, now, __ATOMIC_RELAXED) != now;
}

/* ICommonStateGetter's answers. */
static void note_state(uint32_t cmd, const O2nIpcMsg *resp)
{
    const uint32_t word = o2n_rd32(resp->payload);
    const int byte = resp->payload[0];
    const unsigned long up = LU(g_clock_ms ? g_clock_ms() : 0);
    switch (cmd) {
    case 1: /* ReceiveMessage */
        if (ipc_few(&g_am_lines, AM_LINES)) {
            O2N_INFO("am: message %u (%s) to the game at uptime %lu ms", word, message_name(word),
                     up);
        }
        break;
    case 5: /* GetOperationMode; the game picks its render sizes by it */
        if (changed(&g_op_mode, byte) && ipc_few(&g_am_lines, AM_LINES)) {
            O2N_INFO("am: operation mode %d (%s) at uptime %lu ms", byte,
                     byte == 0 ? "handheld" : byte == 1 ? "docked" : "unknown", up);
        }
        break;
    case 6: /* GetPerformanceMode */
        if (changed(&g_perf_mode, (int)word) && ipc_few(&g_am_lines, AM_LINES)) {
            O2N_INFO("am: performance mode %d (%s) at uptime %lu ms", (int)word,
                     word == 0 ? "normal" : word == 1 ? "boost (docked)" : "unknown", up);
        }
        break;
    case 9: /* GetCurrentFocusState */
        if (!changed(&g_focus, byte)) {
            break;
        }
        if (ipc_few(&g_am_lines, AM_LINES)) {
            O2N_INFO("am: focus state %d (%s) at uptime %lu ms", byte, focus_name(byte), up);
        }
        if (g_focus_hook) {
            g_focus_hook(byte);
        }
        break;
    default:
        break;
    }
}

/* After an answer. resp: NULL if it could not be read. */
void ipc_am_end(const O2nIpcCall *c, const O2nIpcMsg *resp, uint32_t result)
{
    if (!ipc_is_command(c) || !c->req.domain) {
        return;
    }
    if (c->iface == O2N_IF_AM_COMMON_STATE) {
        if (resp && !resp->result && resp->payload && resp->payload_size >= 4) {
            note_state(c->req.cmd, resp);
        }
    } else {
        applet_end(c, result);
    }
}
