/*
 * NetPrefs, a small Workbench editor for AmiNetXDuo interface definitions.
 *
 * This deliberately edits the Roadshow-compatible text files in place.  It
 * owns only the fields shown in the window; comments and every other keyword
 * survive a save byte for byte.  Live changes go through the public commands,
 * so the GUI cannot acquire a second, subtly different interface lifecycle.
 *
 * SPDX-License-Identifier: MIT
 */

#include "tools.h"
#include "netprefs_text.h"
#include "netprefs_layout.h"
#include "aminetxduo/version.h"

#include <exec/libraries.h>
#include <exec/lists.h>
#include <exec/memory.h>
#include <exec/tasks.h>
#include <dos/dostags.h>
#include <graphics/gfxbase.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <intuition/classusr.h>
#include <intuition/gadgetclass.h>
#include <intuition/imageclass.h>
#include <intuition/screens.h>
#include <libraries/asl.h>
#include <libraries/gadtools.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <utility/tagitem.h>
#include "updprefs_file.h"

const char *const tool_name = "NetPrefs";

static const char version_tag[] __attribute__((used)) =
    TOOL_VERSTAG("NetPrefs");

struct IntuitionBase *IntuitionBase;
struct GfxBase       *GfxBase;
struct Library       *GadToolsBase;
struct Library       *AslBase;

#define NP_MAX_INTERFACES  32
#define NP_PATH_LEN        192
#define NP_FILE_MAX        (256UL * 1024UL)
#define NP_VALUE_LEN       160
#ifdef AMINETXDUO_PTP
#define NP_SAVE_FIELDS     27
#else
#define NP_SAVE_FIELDS     24
#endif
/* Roadshow and the live status ABI expose at most 15 name characters. */
#define NP_IFNAME_LEN      16
#define NP_DNS_FIELDS      2
/* Every active nameserver line is kept in place, these and the rest. */
#define NP_DNS_LINES       8
#define NP_RESOLVER        "DEVS:Internet/name_resolution"

enum
{
    GID_INTERFACE = 1,
    GID_PANEL,
    GID_NEW,
    GID_NAME,
    GID_ID,
    GID_DEVICE,
    GID_DEVICE_BROWSE,
    GID_UNIT,
    GID_CARD,
    GID_HWADDRESS,
    GID_IPV4,
    GID_ADDRESS,
    GID_NETMASK,
    GID_GATEWAY,
    GID_IPV6,
    GID_ADDRESS6_1,
    GID_ADDRESS6_2,
    GID_GATEWAY6,
    GID_MDNS,
    GID_STATE,
    GID_BOOT,
    GID_PRIORITY,
    GID_DOWN_OFFLINE,
    GID_INIT_DELAY,
    GID_PROMISCUOUS,
    GID_MTU,
    GID_RXBUFFER,
    GID_IPREQUESTS,
    GID_ARPREQUESTS,
    GID_WRITEREQUESTS,
    GID_STATUS,
    GID_SAVE,
    GID_APPLY,
    GID_LIVE_ACTION,
    GID_REMOVE,
    GID_CLOSE,
    GID_DNS_1,
    GID_DNS_2,
#ifdef AMINETXDUO_PTP
    GID_PTP,
    GID_DESTINATION,
    GID_DESTINATION6,
#endif
    /* Last, so that every ID above stays what tests/tools/run-netprefs.sh
       clicks. */
    GID_UPD_AUTO = 64,
    GID_UPD_CHANNEL,
    GID_UPD_USE,
    GID_UPD_CHECK,
};

enum
{
    NP_PANEL_GENERAL,
    NP_PANEL_IPV4,
    NP_PANEL_IPV6,
    NP_PANEL_DEVICE,
    NP_PANEL_TUNING,
    NP_PANEL_UPDATES,
    NP_PANEL_COUNT
};

enum
{
    NP_LIVE_UNKNOWN = -1,
    NP_LIVE_NOT_SAVED,
    NP_LIVE_STACK_STOPPED,
    NP_LIVE_NOT_ADDED,
    NP_LIVE_OFFLINE,
    NP_LIVE_ONLINE,
    NP_LIVE_UNAVAILABLE
};

typedef struct NetPrefs
{
    struct Screen *screen;
    struct Window *window;
    struct Gadget *gadgets;
    struct Gadget *panel_gadgets[NP_PANEL_COUNT];
    LONG           panel_gadget_count[NP_PANEL_COUNT];
    APTR           visual;
    struct Gadget *g_interface;
    struct Gadget *g_panel;
    struct Gadget *g_name;
    struct Gadget *g_id;
    struct Gadget *g_device;
    struct Gadget *g_device_browse;
    APTR           browse_frame;
    struct DrawInfo *browse_draw_info;
    struct Gadget *g_unit;
    struct Gadget *g_card;
    struct Gadget *g_hwaddress;
    struct Gadget *g_ipv4;
    struct Gadget *g_address;
    struct Gadget *g_netmask;
    struct Gadget *g_gateway;
    struct Gadget *g_dns[NP_DNS_FIELDS];
    struct Gadget *g_ipv6;
    struct Gadget *g_address6[AMI_CFG_MAX_ADDRESS6];
    struct Gadget *g_gateway6;
#ifdef AMINETXDUO_PTP
    struct Gadget *g_ptp;
    struct Gadget *g_destination;
    struct Gadget *g_destination6;
#endif
    struct Gadget *g_mdns;
    struct Gadget *g_state;
    struct Gadget *g_boot;
    struct Gadget *g_priority;
    struct Gadget *g_down_offline;
    struct Gadget *g_init_delay;
    struct Gadget *g_promiscuous;
    struct Gadget *g_mtu;
    struct Gadget *g_rxbuffer;
    struct Gadget *g_iprequests;
    struct Gadget *g_arprequests;
    struct Gadget *g_writerequests;
    struct Gadget *g_status;
    struct Gadget *g_apply;
    struct Gadget *g_upd_auto;
    struct Gadget *g_upd_channel;
    struct Gadget *g_live_status;
    struct Gadget *live_online_gadgets;
    struct Gadget *live_offline_gadgets;
    struct Gadget *g_live_online;
    struct Gadget *g_live_offline;
    struct Gadget *g_live_action;
    struct List    interface_list;
    struct Node    interface_nodes[NP_MAX_INTERFACES];
    char           names[NP_MAX_INTERFACES][TOOL_NAME_LEN];
    ULONG          count;
    LONG           selected;
    ULONG          active_panel;
    LONG           live_state;
    ULONG          loaded_iptype;   /* CONFIGURE of the file in the form */
    struct TextAttr *text_attr;     /* gadget font: the screen's or topaz 8 */
    struct TextFont *font;          /* the same, open, for Text() */
    NpLayout       layout;
} NetPrefs;

static NetPrefs np = { .selected = -1, .live_state = NP_LIVE_UNKNOWN };
static char np_address[16];
static char np_netmask[16];
static char np_gateway[16];
#ifdef AMINETXDUO_PTP
static char np_destination[16];
static char np_destination6[AMI_CFG_IP6_STRLEN];
#endif
/* The name servers the form showed: name_resolution is written only when
   they are edited. */
static char np_dns[NP_DNS_FIELDS][NP_TEXT_VALUE_LEN];
static char np_address6[AMI_CFG_MAX_ADDRESS6][AMI_CFG_IP6_STRLEN + 5];
static char np_gateway6[AMI_CFG_IP6_STRLEN];
static char np_hwaddress[18];
static char np_status[128];

static VOID show_panel(ULONG which);
static VOID detach_panel(ULONG which);
static VOID select_panel(ULONG which);
static LONG live_state_of(const char *name);

static ULONG text_len(const char *s)
{
    ULONG n = 0;
    while (s != NULL && s[n] != '\0') n++;
    return n;
}

static BOOL sane_name(const char *s)
{
    return np_interface_name_safe(s, NP_IFNAME_LEN) ? TRUE : FALSE;
}

static VOID decimal(ULONG value, char *out, ULONG outlen)
{
    char  rev[12];
    ULONG n = 0;
    ULONG i;

    if (outlen == 0) return;
    do
    {
        rev[n++] = (char)('0' + value % 10UL);
        value /= 10UL;
    } while (value != 0 && n < sizeof(rev));

    i = 0;
    while (n != 0 && i + 1 < outlen) out[i++] = rev[--n];
    out[i] = '\0';
}

static VOID signed_decimal(LONG value, char *out, ULONG outlen)
{
    ULONG magnitude;

    if (value < 0)
    {
        if (outlen < 2) return;
        out[0] = '-';
        magnitude = (ULONG)(-(value + 1)) + 1UL;
        decimal(magnitude, out + 1, outlen - 1);
    }
    else
        decimal((ULONG)value, out, outlen);
}

static VOID requester(const char *body)
{
    struct EasyStruct easy;

    easy.es_StructSize   = sizeof(easy);
    easy.es_Flags        = 0;
    easy.es_Title        = (STRPTR)"AmiNetXDuo NetPrefs";
    easy.es_TextFormat   = (STRPTR)body;
    easy.es_GadgetFormat = (STRPTR)"OK";
    (VOID)EasyRequestArgs(np.window, &easy, NULL, NULL);
}

/* TRUE for the first of two buttons. */
static BOOL choose(const char *body, const char *buttons)
{
    struct EasyStruct easy;

    easy.es_StructSize   = sizeof(easy);
    easy.es_Flags        = 0;
    easy.es_Title        = (STRPTR)"AmiNetXDuo NetPrefs";
    easy.es_TextFormat   = (STRPTR)body;
    easy.es_GadgetFormat = (STRPTR)buttons;
    return (BOOL)(EasyRequestArgs(np.window, &easy, NULL, NULL) == 1);
}

static BOOL confirm(const char *body, const char *yes)
{
    char buttons[48];

    tool_copy_string(buttons, sizeof(buttons), yes);
    tool_copy_string(buttons + text_len(buttons),
                     sizeof(buttons) - text_len(buttons), "|Cancel");
    return choose(body, buttons);
}

static VOID set_status(const char *s)
{
    struct TagItem tags[2];

    tool_copy_string(np_status, sizeof(np_status), s);
    if (np.window == NULL || np.g_status == NULL) return;
    tags[0].ti_Tag  = GTTX_Text;
    tags[0].ti_Data = (ULONG)np_status;
    tags[1].ti_Tag  = TAG_DONE;
    tags[1].ti_Data = 0;
    GT_SetGadgetAttrsA(np.g_status, np.window, NULL, tags);
}

static char *string_value(struct Gadget *g)
{
    struct StringInfo *si = (struct StringInfo *)g->SpecialInfo;
    return (si != NULL && si->Buffer != NULL) ? (char *)si->Buffer : (char *)"";
}

static LONG integer_value(struct Gadget *g)
{
    struct StringInfo *si = (struct StringInfo *)g->SpecialInfo;
    return (si != NULL) ? si->LongInt : 0;
}

static BOOL checked(struct Gadget *g)
{
    return (BOOL)((g->Flags & GFLG_SELECTED) != 0);
}

/*
 * Set while load_form() or clear_form() fills the pages with none of them in
 * the window: each page's gadgets are then set with no window, which GadTools
 * accepts from V39, and nothing is drawn until the page shown is attached.
 */
static BOOL np_filling_detached;

static BOOL in_panel(const struct Gadget *g)
{
    const struct Gadget *p;
    ULONG i;
    LONG n;

    for (i = 0; i < NP_PANEL_COUNT; i++)
        for (p = np.panel_gadgets[i], n = 0;
             p != NULL && n < np.panel_gadget_count[i];
             p = p->NextGadget, n++)
            if (p == g) return TRUE;
    return FALSE;
}

static VOID set_attr(struct Gadget *g, ULONG tag, ULONG value)
{
    struct TagItem tags[2];
    tags[0].ti_Tag = tag; tags[0].ti_Data = value;
    tags[1].ti_Tag = TAG_DONE; tags[1].ti_Data = 0;
    GT_SetGadgetAttrsA(g,
                       (np_filling_detached && in_panel(g)) ? NULL : np.window,
                       NULL, tags);
}

/*
 * A page's gadget while another page is shown.  GadTools re-adds a string
 * gadget to the window it is given when it changes the text, so a page that
 * is not attached gets no window: from V39 that is accepted; V37 keeps the
 * old text until the definition is loaded again.
 */
static VOID set_page_attr(struct Gadget *g, ULONG page, ULONG tag, ULONG value)
{
    struct TagItem tags[2];

    if (page == np.active_panel || np_filling_detached)
    {
        set_attr(g, tag, value);
        return;
    }
    if (GadToolsBase->lib_Version < 39) return;
    tags[0].ti_Tag = tag; tags[0].ti_Data = value;
    tags[1].ti_Tag = TAG_DONE; tags[1].ti_Data = 0;
    GT_SetGadgetAttrsA(g, NULL, NULL, tags);
}

/*
 * Filling the form used to show every page in turn, so loading a definition
 * flashed five pages past.  From GadTools V39 the pages are filled detached
 * and the one shown is drawn once; V37 needs the window, and keeps the walk.
 */
static ULONG begin_fill(VOID)
{
    ULONG shown = np.active_panel;

    if (np.window != NULL && shown < NP_PANEL_COUNT &&
        GadToolsBase->lib_Version >= 39)
    {
        detach_panel(shown);
        np.active_panel = NP_PANEL_COUNT;
        np_filling_detached = TRUE;
    }
    return shown;
}

static VOID fill_panel(ULONG which)
{
    if (!np_filling_detached) show_panel(which);
}

static VOID end_fill(ULONG shown)
{
    np_filling_detached = FALSE;
    show_panel(shown < NP_PANEL_COUNT ? shown : NP_PANEL_GENERAL);
}

/* Keep the editable DEVICE field.  The requester only supplies another way
 * to fill it, and cancellation must not disturb unsaved edits. */
static VOID browse_device(VOID)
{
    const char *current = string_value(np.g_device);
    const char *file = (const char *)FilePart(current);
    char drawer[AMI_CFG_PATH_LEN];
    char selected[AMI_CFG_PATH_LEN];
    struct TagItem tags[7];
    struct FileRequester *req;
    ULONG prefix = (ULONG)(file - current);

    if (prefix >= sizeof(drawer))
    {
        requester("Device path too long.");
        return;
    }
    if (prefix != 0)
    {
        CopyMem((APTR)current, drawer, prefix);
        drawer[prefix] = '\0';
    }
    else
        tool_copy_string(drawer, sizeof(drawer), "DEVS:Networks");

    AslBase = OpenLibrary("asl.library", 37);
    if (AslBase == NULL)
    {
        requester("asl.library V37 required.");
        return;
    }
    tags[0].ti_Tag = ASLFR_Window;         tags[0].ti_Data = (ULONG)np.window;
    tags[1].ti_Tag = ASLFR_SleepWindow;    tags[1].ti_Data = TRUE;
    tags[2].ti_Tag = ASLFR_TitleText;
    tags[2].ti_Data = (ULONG)"Select a SANA-II device";
    tags[3].ti_Tag = ASLFR_InitialDrawer;  tags[3].ti_Data = (ULONG)drawer;
    tags[4].ti_Tag = ASLFR_InitialFile;    tags[4].ti_Data = (ULONG)file;
    tags[5].ti_Tag = ASLFR_RejectIcons;    tags[5].ti_Data = TRUE;
    tags[6].ti_Tag = TAG_DONE;             tags[6].ti_Data = 0;

    req = (struct FileRequester *)AllocAslRequest(ASL_FileRequest, tags);
    if (req == NULL)
        requester("The file requester could not be opened.");
    else
    {
        if (AslRequest(req, NULL) && req->fr_File != NULL &&
            req->fr_File[0] != '\0')
        {
            const char *chosen_drawer = req->fr_Drawer != NULL
                                      ? (const char *)req->fr_Drawer : "";
            if (text_len(chosen_drawer) >= sizeof(selected) ||
                text_len((const char *)req->fr_File) >= sizeof(selected))
                requester("The selected device path is too long.");
            else
            {
                tool_copy_string(selected, sizeof(selected), chosen_drawer);
                if (!AddPart(selected, req->fr_File, sizeof(selected)))
                    requester("The selected device path is too long.");
                else
                    set_attr(np.g_device, GTST_String, (ULONG)selected);
            }
        }
        FreeAslRequest(req);
    }
    CloseLibrary(AslBase);
    AslBase = NULL;
}

/*
 * The Name gadget lives on the General page.  GA_Disabled through GadTools
 * refreshes the gadget into the window whether or not its page is attached:
 * a Save made from the Device page drew the disabled Name gadget over that
 * page's first line ("DeName"), and the page switches that followed hung the
 * whole machine (A1200, 2026-09-19, twice, reproducibly: New, Save from the
 * Device page, cycle to General, click a checkbox).  Off its page only the
 * flag changes; the page's AddGList + RefreshGList draws it when it returns.
 */
static VOID set_name_locked(BOOL locked)
{
    if (np.active_panel == NP_PANEL_GENERAL)
        set_attr(np.g_name, GA_Disabled, (ULONG)locked);
    else if (locked)
        np.g_name->Flags |= GFLG_DISABLED;
    else
        np.g_name->Flags &= (UWORD)~GFLG_DISABLED;
}

static VOID set_static_fields(BOOL enabled)
{
    ULONG i;

    set_attr(np.g_address, GA_Disabled, (ULONG)!enabled);
    set_attr(np.g_netmask, GA_Disabled, (ULONG)!enabled);
    set_attr(np.g_gateway, GA_Disabled, (ULONG)!enabled);
    for (i = 0; i < NP_DNS_FIELDS; i++)
        set_attr(np.g_dns[i], GA_Disabled, (ULONG)!enabled);
#ifdef AMINETXDUO_PTP
    set_attr(np.g_destination, GA_Disabled, (ULONG)!enabled);
#endif
}

static VOID set_static6_fields(BOOL enabled)
{
    ULONG i;
    for (i = 0; i < AMI_CFG_MAX_ADDRESS6; i++)
        set_attr(np.g_address6[i], GA_Disabled, (ULONG)!enabled);
    set_attr(np.g_gateway6, GA_Disabled, (ULONG)!enabled);
#ifdef AMINETXDUO_PTP
    set_attr(np.g_destination6, GA_Disabled, (ULONG)!enabled);
#endif
}

/* For a path that may name an absent assign or volume: no requester. */
static BOOL quiet_exists(const char *path)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR saved = me->pr_WindowPtr;
    BOOL found;

    me->pr_WindowPtr = (APTR)-1L;
    found = tool_exists(path);
    me->pr_WindowPtr = saved;
    return found;
}

/* As Install-AmiNetXDuo's C_PREFIX: a drawer installation names its own
   commands through AmiNetXDuo:, because C: reaches that drawer last. */
static const char *boot_prefix(VOID)
{
    return quiet_exists("AmiNetXDuo:C/AddNetInterface") ? "AmiNetXDuo:C/"
                                                        : "C:";
}

static BOOL ensure_dir(const char *path)
{
    BPTR lock;

    if (tool_exists(path)) return TRUE;
    lock = CreateDir((CONST_STRPTR)path);
    if (lock == (BPTR)0) return FALSE;
    UnLock(lock);
    return TRUE;
}

static char *read_file(const char *path, ULONG *length, BOOL missing_ok)
{
    BPTR  fh;
    LONG  size;
    LONG  got;
    char *data;

    *length = 0;
    fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (fh == (BPTR)0)
    {
        if (!missing_ok) requester("The file could not be opened.");
        return NULL;
    }
    if (Seek(fh, 0, OFFSET_END) < 0)
    {
        Close(fh);
        requester("The file size could not be read.");
        return NULL;
    }
    /* AmigaDOS Seek() returns the previous position.  After moving to the
       end, moving back to the beginning therefore returns the file size. */
    size = Seek(fh, 0, OFFSET_BEGINNING);
    if (size < 0 || (ULONG)size > NP_FILE_MAX)
    {
        Close(fh);
        requester("File too large.");
        return NULL;
    }
    data = (char *)ami_alloc((ULONG)size + 1UL);
    if (data == NULL)
    {
        Close(fh);
        requester("Not enough memory.");
        return NULL;
    }
    got = Read(fh, data, size);
    Close(fh);
    if (got != size)
    {
        ami_free(data);
        requester("Only part of the file could be read.");
        return NULL;
    }
    data[size] = '\0';
    *length = (ULONG)size;
    return data;
}

/* Temporary and rollback names end in .info, so the interface scanner can
 * never mistake a half-completed transaction for another interface. */
static BOOL replace_file(const char *path, const char *data, ULONG length)
{
    char tmp[NP_PATH_LEN];
    char old[NP_PATH_LEN];
    BPTR fh;
    LONG wrote;
    BOOL had_old;

    tool_copy_string(tmp, sizeof(tmp), path);
    tool_copy_string(tmp + text_len(tmp), sizeof(tmp) - text_len(tmp),
                     ".new.info");
    tool_copy_string(old, sizeof(old), path);
    tool_copy_string(old + text_len(old), sizeof(old) - text_len(old),
                     ".old.info");

    (VOID)DeleteFile((CONST_STRPTR)tmp);
    fh = Open((CONST_STRPTR)tmp, MODE_NEWFILE);
    if (fh == (BPTR)0) return FALSE;
    wrote = Write(fh, (APTR)data, (LONG)length);
    Close(fh);
    if (wrote != (LONG)length)
    {
        (VOID)DeleteFile((CONST_STRPTR)tmp);
        return FALSE;
    }

    had_old = tool_exists(path);
    if (had_old)
    {
        (VOID)DeleteFile((CONST_STRPTR)old);
        if (!Rename((CONST_STRPTR)path, (CONST_STRPTR)old))
        {
            (VOID)DeleteFile((CONST_STRPTR)tmp);
            return FALSE;
        }
    }
    if (!Rename((CONST_STRPTR)tmp, (CONST_STRPTR)path))
    {
        if (had_old) (VOID)Rename((CONST_STRPTR)old, (CONST_STRPTR)path);
        (VOID)DeleteFile((CONST_STRPTR)tmp);
        return FALSE;
    }
    if (had_old) (VOID)DeleteFile((CONST_STRPTR)old);
    return TRUE;
}

static BOOL append_bytes(char *out, ULONG cap, ULONG *used,
                         const char *data, ULONG length)
{
    ULONG i;
    if (*used + length > cap) return FALSE;
    for (i = 0; i < length; i++) out[(*used)++] = data[i];
    return TRUE;
}

static char *patch_fields(const char *old, ULONG oldlen, NpTextField *fields,
                          ULONG count, ULONG *newlen)
{
    ULONG cap = oldlen + 1024UL;
    char *out = (char *)ami_alloc(cap);
    size_t used = 0;

    if (out == NULL) return NULL;
    if (!np_text_patch(old, oldlen, fields, count, out, cap, &used))
    {
        ami_free(out);
        return NULL;
    }
    *newlen = (ULONG)used;
    return out;
}

/* name_resolution where the stack reads it: the drawer's own copy when there
   is one, the system's otherwise (ami_cfg_resolve). */
static const char *resolver_path(char *buf, ULONG len)
{
    return ami_cfg_resolve(NP_RESOLVER, buf, len);
}

/* The first name servers the stack is given, "" for none. */
static VOID load_dns(VOID)
{
    char resolved[AMI_CFG_PATH_LEN];
    ULONG len = 0, found = 0, i;
    char *data = read_file(resolver_path(resolved, sizeof(resolved)), &len,
                           TRUE);

    if (data != NULL)
    {
        found = (ULONG)np_text_values(data, len, "nameserver", np_dns,
                                      NP_DNS_FIELDS);
        ami_free(data);
    }
    for (i = found; i < NP_DNS_FIELDS; i++) np_dns[i][0] = '\0';
}

/* Static: a Shell command's 4 KB is not this tool's, but the frame is. */
static char np_dns_lines[NP_DNS_LINES][NP_TEXT_VALUE_LEN];
static NpTextField np_dns_fields[NP_DNS_LINES];

/* The first two nameserver lines become first and second ("" removes one);
   later lines, comments and other keywords stay.  remove drops every
   nameserver line. */
static BOOL write_dns(const char *first, const char *second, BOOL remove)
{
    static const char heading[] =
        "; DEVS:Internet/name_resolution, written by AmiNetXDuo NetPrefs.\n";
    char resolved[AMI_CFG_PATH_LEN];
    const char *path = resolver_path(resolved, sizeof(resolved));
    BOOL existed = tool_exists(path);
    ULONG len = 0, count, i, cap;
    size_t used = 0;
    char *old = read_file(path, &len, (BOOL)!existed);
    char *out;
    BOOL ok;

    if (old == NULL && existed) return FALSE;
    if (old == NULL)
    {
        if (!ensure_dir("DEVS:Internet")) return FALSE;
        len = sizeof(heading) - 1;
        old = (char *)ami_alloc(len + 1);
        if (old == NULL) return FALSE;
        for (i = 0; i <= len; i++) old[i] = heading[i];
    }
    count = (ULONG)np_text_values(old, len, "nameserver", np_dns_lines,
                                  NP_DNS_LINES);
    if (count < NP_DNS_FIELDS) count = NP_DNS_FIELDS;
    for (i = 0; i < count; i++)
    {
        const char *value = i == 0 ? first : i == 1 ? second : np_dns_lines[i];

        np_dns_fields[i].key = "nameserver";
        np_dns_fields[i].value =
            (!remove && value != NULL && value[0] != '\0') ? value : NULL;
        np_dns_fields[i].seen = FALSE;
    }
    cap = len + 2UL * NP_DNS_FIELDS * (NP_TEXT_VALUE_LEN + 12UL) + 2UL;
    out = (char *)ami_alloc(cap);
    ok = (BOOL)(out != NULL &&
                np_text_patch_sep(old, len, np_dns_fields, count, " ",
                                  out, cap, &used) &&
                replace_file(path, out, (ULONG)used));
    if (out != NULL) ami_free(out);
    ami_free(old);
    return ok;
}

/* The running stack reads name_resolution when it starts, not when an
   interface is added: TRUE when it is running without the first server
   the form saved, so the status line can say so. */
static BOOL dns_pending(VOID)
{
    static char live[TOOL_NAME_SERVERS_MAX][AMI_CFG_IP6_STRLEN];
    ULONG n, i;

    if (np_dns[0][0] == '\0' || !tool_stack_library_running()) return FALSE;
    n = tool_stack_name_servers(live, (ULONG)TOOL_NAME_SERVERS_MAX);
    for (i = 0; i < n; i++)
        if (tool_stricmp(live[i], np_dns[0]) == 0) return FALSE;
    return TRUE;
}

static BOOL line_command(const char *line, ULONG len, const char *name,
                         BOOL *commented, BOOL *wildcard)
{
    int was_commented, was_wildcard;
    int matched = np_startup_line(line, len, name, &was_commented, &was_wildcard);
    *commented = was_commented ? TRUE : FALSE;
    *wildcard = was_wildcard ? TRUE : FALSE;
    return matched ? TRUE : FALSE;
}

static BOOL query_boot_state(const char *name, BOOL *enabled,
                             BOOL *by_wildcard, BOOL *by_exact)
{
    ULONG len;
    BOOL exists = tool_exists("S:Network-Startup");
    char *data = read_file("S:Network-Startup", &len, (BOOL)!exists);
    ULONG at = 0;
    BOOL found = FALSE;

    *enabled = FALSE;
    if (by_wildcard != NULL) *by_wildcard = FALSE;
    if (by_exact != NULL) *by_exact = FALSE;
    if (data == NULL) return (BOOL)!exists;
    while (at < len)
    {
        ULONG start = at;
        BOOL commented, wildcard;
        while (at < len && data[at] != '\n') at++;
        if (at < len) at++;
        if (line_command(data + start, at - start, name, &commented, &wildcard) &&
            !commented)
        {
            found = TRUE;
            if (wildcard)
            {
                if (by_wildcard != NULL) *by_wildcard = TRUE;
            }
            else if (by_exact != NULL)
                *by_exact = TRUE;
        }
    }
    ami_free(data);
    *enabled = found;
    return TRUE;
}

static BOOL boot_state(const char *name, BOOL *by_wildcard, BOOL *by_exact)
{
    BOOL enabled;

    if (!query_boot_state(name, &enabled, by_wildcard, by_exact))
        return FALSE;
    return enabled;
}

static BOOL set_boot_state(const char *name, BOOL enabled, BOOL removing)
{
    ULONG len = 0, at = 0, used = 0;
    ULONG extra = text_len(name) + 128;
    const char *prefix = boot_prefix();
    BOOL startup_exists = tool_exists("S:Network-Startup");
    char *old = read_file("S:Network-Startup", &len,
                          (BOOL)!startup_exists);
    char *out;
    size_t block = 0;
    BOOL exact = FALSE, wildcard_active = FALSE;

    /* An unreadable startup file is not an empty one.  Treating it as empty
       here would replace policy we could not inspect. */
    if (old == NULL && startup_exists) return FALSE;
    if (old == NULL)
    {
        old = (char *)ami_alloc(1);
        if (old == NULL) return FALSE;
        old[0] = '\0';
    }
    /* An Installer Wi-Fi block for this interface is switched whole, the
       WirelessManager start with its AddNetInterface (GitHub #307): with
       the line alone back, the card started unjoined. */
    out = (char *)ami_alloc(len + 256);
    if (out == NULL) { ami_free(old); return FALSE; }
    if (np_wifi_switch(old, len, name, enabled, out, len + 256, &block) == 1)
    {
        ami_free(old);
        old = out;
        len = (ULONG)block;
        exact = enabled;
    }
    else
        ami_free(out);
    out = (char *)ami_alloc(len + extra);
    if (out == NULL) { ami_free(old); return FALSE; }

    while (at < len)
    {
        ULONG start = at;
        BOOL commented, wildcard;
        while (at < len && old[at] != '\n') at++;
        if (at < len) at++;
        if (line_command(old + start, at - start, name, &commented, &wildcard))
        {
            if (wildcard && !commented) wildcard_active = TRUE;
            if (!wildcard && !commented)
            {
                exact = TRUE;
                if (!enabled)
                    if (!append_bytes(out, len + extra, &used, "; ", 2)) goto fail;
            }
            /* A line this tool (or a hand) commented out is the line to give
               back, not a reason to append another: enable/disable cycles
               used to leave one more "; C:AddNetInterface" each time. */
            if (!wildcard && commented && enabled && !exact)
            {
                ULONG p = start;

                exact = TRUE;
                while (p < at && (old[p] == ' ' || old[p] == '\t')) p++;
                if (p < at && old[p] == ';')
                {
                    p++;
                    while (p < at && (old[p] == ' ' || old[p] == '\t')) p++;
                }
                if (!append_bytes(out, len + extra, &used, old + p, at - p)) goto fail;
                continue;
            }
        }
        if (!append_bytes(out, len + extra, &used, old + start, at - start)) goto fail;
    }

    if (!enabled && wildcard_active && !removing)
    {
        requester("S:Network-Startup uses a wildcard line; not changed.");
        goto fail;
    }
    if (enabled && !exact && !wildcard_active)
    {
        if (used != 0 && out[used - 1] != '\n')
            if (!append_bytes(out, len + extra, &used, "\n", 1)) goto fail;
        if (!append_bytes(out, len + extra, &used,
                          "; Added by AmiNetXDuo NetPrefs.\n",
                          text_len("; Added by AmiNetXDuo NetPrefs.\n")) ||
            !append_bytes(out, len + extra, &used, prefix, text_len(prefix)) ||
            !append_bytes(out, len + extra, &used,
                          "AddNetInterface DEVS:NetInterfaces/",
                          text_len("AddNetInterface DEVS:NetInterfaces/")) ||
            !append_bytes(out, len + extra, &used, name, text_len(name)) ||
            !append_bytes(out, len + extra, &used, " QUIET\n", 7)) goto fail;
    }

    if (!replace_file("S:Network-Startup", out, used))
    {
        requester("S:Network-Startup could not be updated.");
        goto fail;
    }
    ami_free(out);
    ami_free(old);
    return TRUE;
fail:
    ami_free(out);
    ami_free(old);
    return FALSE;
}

/*
 * The drawer of the commands beside this tool, or in its C drawer, as a full
 * path.  The command line runs in a Shell of its own, where PROGDIR: is not
 * this program's drawer: "PROGDIR:C/AddNetInterface" there asked for a
 * volume PROGDIR and Save & Start waited on it (GitHub #307).
 */
static BOOL command_dir(char *dir, ULONG len)
{
    static char probe[NP_PATH_LEN];
    BPTR home = GetProgramDir();
    ULONG i;

    if (home == (BPTR)0) return FALSE;
    for (i = 0; i < 2; i++)
    {
        if (!NameFromLock(home, (STRPTR)dir, (LONG)len)) return FALSE;
        if (i == 1 && !AddPart((STRPTR)dir, (STRPTR)"C", len)) return FALSE;
        tool_copy_string(probe, sizeof(probe), dir);
        if (AddPart((STRPTR)probe, (STRPTR)"AddNetInterface", sizeof(probe)) &&
            quiet_exists(probe))
            return TRUE;
    }
    return FALSE;
}

/* Static: the editor's frame budget (tools/check-stack-frames.sh). */
static char np_line[NP_PATH_LEN + 48];
static char np_dir[NP_PATH_LEN];

/* `output` NULL: NIL:; else the file the command's output goes to. */
static LONG run_command_to(const char *command, const char *name, BOOL quiet,
                           const char *output_path)
{
    char *line = np_line;
    char *dir = np_dir;
    const ULONG cap = sizeof(np_line);
    BPTR input;
    BPTR output;
    LONG result;

    /* In a self-contained install C: deliberately searches the system first.
       Use the private commands beside this tool or in its C drawer,
       rather than a stale command belonging to another stack.  The SYS:Prefs
       copy has no siblings and therefore uses C:.  The path is quoted: a
       drawer name may hold a space. */
    if (command_dir(dir, sizeof(np_dir)) &&
        AddPart((STRPTR)dir, (STRPTR)command, sizeof(np_dir)))
    {
        tool_copy_string(line, cap, "\"");
        tool_copy_string(line + text_len(line), cap - text_len(line), dir);
        tool_copy_string(line + text_len(line), cap - text_len(line), "\"");
    }
    else
    {
        tool_copy_string(line, cap,
                         quiet_exists("C:AddNetInterface") ? "C:"
                                                           : "AmiNetXDuo:C/");
        tool_copy_string(line + text_len(line), cap - text_len(line), command);
    }
    tool_copy_string(line + text_len(line), cap - text_len(line), " ");
    tool_copy_string(line + text_len(line), cap - text_len(line), name);
    if (quiet)
        tool_copy_string(line + text_len(line), cap - text_len(line), " QUIET");

    /* A Preferences program must not borrow its launching Shell's streams:
       doing so can pull that screen to the front, and Online/Offline have no
       QUIET option. */
    input = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
    output = Open((CONST_STRPTR)(output_path != NULL ? output_path : "NIL:"),
                  MODE_NEWFILE);
    if (input == (BPTR)0 || output == (BPTR)0)
    {
        if (input != (BPTR)0) Close(input);
        if (output != (BPTR)0) Close(output);
        return -1;
    }
    /* The command runs to completion here -- AddNetInterface with DHCP can
       take a minute -- so the window says so.  The busy pointer is V39. */
    if (np.window != NULL && IntuitionBase->LibNode.lib_Version >= 39)
        SetWindowPointer(np.window, WA_BusyPointer, TRUE, TAG_DONE);
    result = SystemTags((CONST_STRPTR)line,
                        SYS_Input, (ULONG)input,
                        SYS_Output, (ULONG)output,
                        TAG_DONE);
    if (np.window != NULL && IntuitionBase->LibNode.lib_Version >= 39)
        SetWindowPointer(np.window, WA_Pointer, 0, TAG_DONE);
    /* Synchronous, so the handles stay ours: only SYS_Asynch closes them.
       Left open, the output file stays locked and cannot be read. */
    Close(input);
    Close(output);
    return result;
}

static LONG run_command(const char *command, const char *name, BOOL quiet)
{
    return run_command_to(command, name, quiet, NULL);
}

/* ---------------------------------------------------------- the Updates page.
 * ENVARC:AmiNetXDuo/Update (ENV: at boot), the settings UpdateAmiNetXDuo
 * reads (tests/updater/scenarios.tsv): AUTO=ON|OFF and CHANNEL=RELEASE|
 * PRERELEASE set, every other line (MIRROR=, comments) kept, as the
 * installer's InstallSameFile SETKEY does (updprefs.h).  Save writes
 * ENVARC: and ENV:, Use ENV: alone. */
#define NP_UPD_MAX      1024UL
#define NP_UPD_OUT      "T:NetPrefs-Update"

static char np_upd_tmp[NP_UPD_MAX];
static char np_upd_out[NP_UPD_MAX];
static BOOL np_upd_auto = TRUE;
static BOOL np_active_auto;
static ULONG np_active_channel;
static ULONG np_upd_channel;            /* np_channel_labels[] */

/* The settings into np_upd_auto and np_upd_channel: ENV: first, then
   ENVARC:, the updater's own order. */
static VOID load_updates(VOID)
{
    static const char *const where[] = {
        "ENV:AmiNetXDuo/Update", "ENVARC:AmiNetXDuo/Update"
    };
    static const char *const onoff[] = { "OFF", "ON", NULL };
    static const char *const channels[] = { "RELEASE", "PRERELEASE", NULL };
    char *text = NULL;
    ULONG len = 0, i;

    /* The updater's default channel: the installed version's own. */
    np_upd_channel = 0;
    for (i = 0; AMINETXDUO_VERSION[i] != '\0'; i++)
        if (AMINETXDUO_VERSION[i] == '-') np_upd_channel = 1;
    np_upd_auto = TRUE;

    for (i = 0; i < 2 && text == NULL; i++)
        if (quiet_exists(where[i])) text = read_file(where[i], &len, TRUE);
    if (text == NULL) return;
    /* As the updater reads them: the last valid line wins. */
    np_upd_auto = (BOOL)upd_prefs_word(text, len, "AUTO", onoff, 1);
    np_upd_channel = (ULONG)upd_prefs_word(text, len, "CHANNEL", channels,
                                           (int)np_upd_channel);
    ami_free(text);
}

/* AUTO= and CHANNEL= into <dir>AmiNetXDuo/Update, the rest kept. */
static BOOL write_updates(const char *dir)
{
    static char input[NP_UPD_MAX + 1];
    char path[40], error[128];
    LONG err;

    tool_copy_string(path, sizeof(path), dir);
    tool_copy_string(path + text_len(path), sizeof(path) - text_len(path),
                     "AmiNetXDuo/Update");
    err = upd_write_prefs(path, np_upd_auto ? "AUTO=ON" : "AUTO=OFF",
                          np_upd_channel ? "CHANNEL=PRERELEASE" : "CHANNEL=RELEASE",
                          input, NP_UPD_MAX, np_upd_tmp, np_upd_out, NP_UPD_MAX);
    if (!err) return TRUE;
    if (!Fault(err, (CONST_STRPTR)path, (STRPTR)error, sizeof(error)))
    {
        tool_copy_string(error, sizeof(error), path);
        tool_copy_string(error + text_len(error), sizeof(error) - text_len(error),
                         " error ");
        decimal((ULONG)err, error + text_len(error), sizeof(error) - text_len(error));
    }
    requester(error);
    return FALSE;
}

/* Save (archive) or Use: the page's two settings written. */
static BOOL save_updates(BOOL archive)
{
    np_upd_auto = checked(np.g_upd_auto);
    if ((archive && !write_updates("ENVARC:")) || !write_updates("ENV:"))
        return FALSE;
    np_active_auto = np_upd_auto;
    np_active_channel = np_upd_channel;
    set_status(archive ? "Update settings saved." : "Update settings in use.");
    return TRUE;
}

/* A key=value token of the updater's output (updprefs.h), into
   np_upd_tmp; NULL when there is none. */
static const char *upd_output(const char *text, ULONG len, const char *key)
{
    return upd_output_value(text, len, key, np_upd_tmp, sizeof(np_upd_tmp))
           ? np_upd_tmp : NULL;
}

/* UpdateAmiNetXDuo <words> run, its output read into np_upd_out; the
   length, or -1 when it did not run. */
static LONG run_updater(const char *words)
{
    char *text;
    ULONG len = 0;

    (VOID)DeleteFile((CONST_STRPTR)NP_UPD_OUT);
    if (run_command_to("UpdateAmiNetXDuo", words, FALSE, NP_UPD_OUT) == -1)
        return -1;
    text = quiet_exists(NP_UPD_OUT) ? read_file(NP_UPD_OUT, &len, TRUE) : NULL;
    (VOID)DeleteFile((CONST_STRPTR)NP_UPD_OUT);
    if (text == NULL) return -1;
    if (len >= NP_UPD_MAX) len = NP_UPD_MAX - 1;
    CopyMem(text, np_upd_out, len);
    np_upd_out[len] = '\0';
    ami_free(text);
    return (LONG)len;
}

static VOID say_join(char *out, ULONG cap, const char *a, const char *b,
                     const char *c)
{
    tool_copy_string(out, cap, a);
    tool_copy_string(out + text_len(out), cap - text_len(out), b);
    tool_copy_string(out + text_len(out), cap - text_len(out), c);
}

/* Check now: the settings shown in use, CHECK run, its answer shown; an
   update can be installed from here, which restarts the Amiga. */
static VOID check_now(VOID)
{
    static char body[160];
    static char ver[40];
    const char *v;
    LONG        len;

    /* Check Now can read the current settings even on a read-only ENV:. */
    if ((checked(np.g_upd_auto) != np_active_auto ||
         np_upd_channel != np_active_channel) && !save_updates(FALSE))
        return;
    set_status("Checking for updates...");
    len = run_updater("CHECK");
    set_status("");
    if (len < 0)
    {
        requester("UpdateAmiNetXDuo could not be run.");
        return;
    }
    v = upd_output(np_upd_out, (ULONG)len, "version=");
    tool_copy_string(ver, sizeof(ver), v != NULL ? v : "");
    v = upd_output(np_upd_out, (ULONG)len, "update=");
    if (v != NULL && (tool_stricmp(v, "available") == 0 ||
                      tool_stricmp(v, "skipped") == 0))
    {
        say_join(body, sizeof(body), "AmiNetXDuo ", ver,
                 " is available (installed " AMINETXDUO_VERSION ").\n"
                 "Install it now? The Amiga restarts when it is installed.");
        if (!choose(body, "Install and restart|Later")) return;
        set_status("Installing the update...");
        len = run_updater("INSTALL RESTART");
        set_status("");
        /* Back here: the Amiga did not restart.  Why, from the output. */
        if (len < 0)
        {
            requester("UpdateAmiNetXDuo could not be run.");
            return;
        }
        v = upd_output(np_upd_out, (ULONG)len, "refused=");
        if (v == NULL)
        {
            v = upd_output(np_upd_out, (ULONG)len, "update=");
            if (v != NULL && tool_stricmp(v, "unchanged") == 0)
                say_join(body, sizeof(body), "Nothing was replaced: every "
                         "AmiNetXDuo file is already ", ver, " or is kept "
                         "(another program's, or newer).");
            else if (v != NULL && tool_stricmp(v, "current") == 0)
                say_join(body, sizeof(body), "AmiNetXDuo ",
                         AMINETXDUO_VERSION, " is up to date: nothing to "
                         "install.");
            else if (v != NULL && tool_stricmp(v, "installed") == 0)
                say_join(body, sizeof(body), "AmiNetXDuo ", ver,
                         " is installed.\nRestart the Amiga to use it.");
            else
                say_join(body, sizeof(body), "The update was not installed.",
                         "", "");
        }
        else
        {
            say_join(body, sizeof(body), "The update was not installed (",
                     v, ").");
        }
        requester(body);
    }
    else if (v != NULL && tool_stricmp(v, "current") == 0)
    {
        say_join(body, sizeof(body), "AmiNetXDuo ", ver, " is up to date.");
        requester(body);
    }
    else if (v != NULL && tool_stricmp(v, "foreign_stack") == 0)
        requester("Another TCP/IP stack is running: nothing was checked.");
    else
    {
        v = upd_output(np_upd_out, (ULONG)len, "refused=");
        if (v != NULL)
            say_join(body, sizeof(body), "The check did not complete (", v,
                     ").");
        else
            say_join(body, sizeof(body), "The check did not complete.", "",
                     "");
        requester(body);
    }
}

static VOID sort_names(VOID)
{
    ULONG i;
    for (i = 1; i < np.count; i++)
    {
        char held[TOOL_NAME_LEN];
        LONG j = (LONG)i - 1;
        tool_copy_string(held, sizeof(held), np.names[i]);
        while (j >= 0 && tool_stricmp(np.names[j], held) > 0)
        {
            tool_copy_string(np.names[j + 1], TOOL_NAME_LEN, np.names[j]);
            j--;
        }
        tool_copy_string(np.names[j + 1], TOOL_NAME_LEN, held);
    }
}

static VOID scan_interfaces(VOID)
{
    char resolved[AMI_CFG_PATH_LEN];
    const char *dir = ami_cfg_resolve("DEVS:NetInterfaces", resolved,
                                      sizeof(resolved));
    ULONG i;

    /* GadTools may be walking the old list while it repaints; detach it before
       rebuilding the Exec list in place. */
    if (np.window != NULL && np.g_interface != NULL)
        set_attr(np.g_interface, GTLV_Labels, (ULONG)~0UL);
    np.count = tool_list_dir(dir, np.names, NP_MAX_INTERFACES, NULL);
    sort_names();
    /* NewList() is in amiga.lib, which -nostartfiles tools do not link. */
    np.interface_list.lh_Head = (struct Node *)&np.interface_list.lh_Tail;
    np.interface_list.lh_Tail = NULL;
    np.interface_list.lh_TailPred =
        (struct Node *)&np.interface_list.lh_Head;
    for (i = 0; i < np.count; i++)
    {
        np.interface_nodes[i].ln_Name = np.names[i];
        np.interface_nodes[i].ln_Type = 0;
        np.interface_nodes[i].ln_Pri = 0;
        AddTail(&np.interface_list, &np.interface_nodes[i]);
    }
    if (np.window != NULL && np.g_interface != NULL)
        set_attr(np.g_interface, GTLV_Labels, (ULONG)&np.interface_list);
}

static VOID clear_form(VOID)
{
    ULONG i;
    ULONG restore = begin_fill();

    fill_panel(NP_PANEL_GENERAL);
    set_name_locked(FALSE);
    set_attr(np.g_name, GTST_String, (ULONG)"");
    set_attr(np.g_id, GTST_String, (ULONG)"");
    set_attr(np.g_mdns, GTCB_Checked, FALSE);
    set_attr(np.g_state, GTCB_Checked, TRUE);
    set_attr(np.g_boot, GTCB_Checked, FALSE);
    set_attr(np.g_priority, GTIN_Number, 0);
#ifdef AMINETXDUO_PTP
    set_attr(np.g_ptp, GTCB_Checked, FALSE);
#endif
    fill_panel(NP_PANEL_DEVICE);
    set_attr(np.g_device, GTST_String, (ULONG)"");
    set_attr(np.g_unit, GTIN_Number, 0);
    set_attr(np.g_card, GTST_String, (ULONG)"");
    set_attr(np.g_hwaddress, GTST_String, (ULONG)"");
    set_attr(np.g_down_offline, GTCB_Checked, FALSE);
    set_attr(np.g_init_delay, GTCB_Checked, FALSE);
    set_attr(np.g_promiscuous, GTCB_Checked, FALSE);
    fill_panel(NP_PANEL_IPV4);
    set_attr(np.g_ipv4, GTCY_Active, AMI_IPTYPE_DHCP);
    set_attr(np.g_address, GTST_String, (ULONG)"");
    set_attr(np.g_netmask, GTST_String, (ULONG)"");
    set_attr(np.g_gateway, GTST_String, (ULONG)"");
#ifdef AMINETXDUO_PTP
    set_attr(np.g_destination, GTST_String, (ULONG)"");
#endif
    load_dns();
    for (i = 0; i < NP_DNS_FIELDS; i++)
        set_attr(np.g_dns[i], GTST_String, (ULONG)np_dns[i]);
    set_static_fields(FALSE);
    np.loaded_iptype = AMI_IPTYPE_DHCP;
    fill_panel(NP_PANEL_IPV6);
    set_attr(np.g_ipv6, GTCY_Active, AMI_IP6TYPE_AUTO);
#ifndef AMINETXDUO_IPV6
    set_attr(np.g_ipv6, GA_Disabled, TRUE);
#endif
    for (i = 0; i < AMI_CFG_MAX_ADDRESS6; i++)
        set_attr(np.g_address6[i], GTST_String, (ULONG)"");
    set_attr(np.g_gateway6, GTST_String, (ULONG)"");
#ifdef AMINETXDUO_PTP
    set_attr(np.g_destination6, GTST_String, (ULONG)"");
#endif
    set_static6_fields(FALSE);
    fill_panel(NP_PANEL_TUNING);
    set_attr(np.g_mtu, GTIN_Number, 0);
    set_attr(np.g_rxbuffer, GTIN_Number, 0);
    set_attr(np.g_iprequests, GTIN_Number, 0);
    set_attr(np.g_arprequests, GTIN_Number, 0);
    set_attr(np.g_writerequests, GTIN_Number, 0);
    np.selected = -1;
    set_status("New interface.");
    end_fill(restore);
}

static VOID format_ip6_prefix(const AmiIp6Address *address, char *out,
                              ULONG outlen)
{
    char prefix[12];
    ULONG used;

    ami_config_format_ip6(address->addr, out, outlen);
    used = text_len(out);
    if (used + 2 >= outlen) return;
    out[used++] = '/';
    out[used] = '\0';
    decimal(address->prefix, prefix, sizeof(prefix));
    tool_copy_string(out + used, outlen - used, prefix);
}

static VOID load_form(LONG index)
{
    AmiIfConfig cfg;
    BOOL wildcard;
    ULONG i;
    ULONG restore;

    if (index < 0 || (ULONG)index >= np.count) { clear_form(); return; }
    if (ami_config_load_interface(np.names[index], &cfg) != AMI_CFG_OK)
    {
        set_attr(np.g_interface, GTLV_Selected,
                 np.selected >= 0 ? (ULONG)np.selected : (ULONG)~0UL);
        requester("Interface definition could not be parsed.");
        return;
    }
    np.selected = index;
#ifdef AMINETXDUO_PTP
    if (cfg.destination != 0)
        ami_config_format_ip(cfg.destination, np_destination,
                             sizeof(np_destination));
    else
        np_destination[0] = '\0';
    if (cfg.have_destination6)
        ami_config_format_ip6(cfg.destination6, np_destination6,
                              sizeof(np_destination6));
    else
        np_destination6[0] = '\0';
#endif
    ami_config_format_ip(cfg.address, np_address, sizeof(np_address));
    ami_config_format_ip(cfg.netmask, np_netmask, sizeof(np_netmask));
    ami_config_format_ip(cfg.gateway, np_gateway, sizeof(np_gateway));
    for (i = 0; i < AMI_CFG_MAX_ADDRESS6; i++)
    {
        if (i < cfg.address6_count)
            format_ip6_prefix(&cfg.address6[i], np_address6[i],
                              sizeof(np_address6[i]));
        else
            np_address6[i][0] = '\0';
    }
    if (cfg.have_gateway6)
        ami_config_format_ip6(cfg.gateway6, np_gateway6, sizeof(np_gateway6));
    else
        np_gateway6[0] = '\0';
    if (cfg.have_hw_address)
        tool_format_mac(cfg.hw_address, np_hwaddress, sizeof(np_hwaddress));
    else
        np_hwaddress[0] = '\0';
    restore = begin_fill();

    fill_panel(NP_PANEL_GENERAL);
    set_attr(np.g_name, GTST_String, (ULONG)cfg.name);
    set_name_locked(TRUE);
    set_attr(np.g_id, GTST_String, (ULONG)cfg.id);
    set_attr(np.g_mdns, GTCB_Checked, (ULONG)cfg.mdns);
    set_attr(np.g_state, GTCB_Checked, (ULONG)cfg.up);
    set_attr(np.g_boot, GTCB_Checked,
             (ULONG)boot_state(cfg.name, &wildcard, NULL));
    set_attr(np.g_priority, GTIN_Number, (ULONG)(LONG)cfg.priority);
#ifdef AMINETXDUO_PTP
    set_attr(np.g_ptp, GTCB_Checked,
             (ULONG)(cfg.point_to_point == AMI_CFG_PTP_YES));
#endif
    fill_panel(NP_PANEL_DEVICE);
    set_attr(np.g_device, GTST_String, (ULONG)cfg.device);
    set_attr(np.g_unit, GTIN_Number, cfg.unit);
    set_attr(np.g_card, GTST_String, (ULONG)cfg.card);
    set_attr(np.g_hwaddress, GTST_String, (ULONG)np_hwaddress);
    set_attr(np.g_down_offline, GTCB_Checked, (ULONG)cfg.down_goes_offline);
    set_attr(np.g_init_delay, GTCB_Checked, (ULONG)cfg.requires_init_delay);
    set_attr(np.g_promiscuous, GTCB_Checked, (ULONG)cfg.promiscuous);
    fill_panel(NP_PANEL_IPV4);
    set_attr(np.g_ipv4, GTCY_Active, (ULONG)cfg.iptype);
    set_attr(np.g_address, GTST_String,
             (ULONG)(cfg.address != 0 ? np_address : ""));
    set_attr(np.g_netmask, GTST_String,
             (ULONG)(cfg.netmask != 0 ? np_netmask : ""));
    set_attr(np.g_gateway, GTST_String,
             (ULONG)(cfg.gateway != 0 ? np_gateway : ""));
#ifdef AMINETXDUO_PTP
    set_attr(np.g_destination, GTST_String, (ULONG)np_destination);
#endif
    load_dns();
    for (i = 0; i < NP_DNS_FIELDS; i++)
        set_attr(np.g_dns[i], GTST_String, (ULONG)np_dns[i]);
    set_static_fields((BOOL)(cfg.iptype == AMI_IPTYPE_STATIC));
    np.loaded_iptype = cfg.iptype;
    fill_panel(NP_PANEL_IPV6);
    set_attr(np.g_ipv6, GTCY_Active, (ULONG)cfg.ip6type);
#ifndef AMINETXDUO_IPV6
    set_attr(np.g_ipv6, GA_Disabled, TRUE);
#endif
    for (i = 0; i < AMI_CFG_MAX_ADDRESS6; i++)
        set_attr(np.g_address6[i], GTST_String, (ULONG)np_address6[i]);
    set_attr(np.g_gateway6, GTST_String, (ULONG)np_gateway6);
#ifdef AMINETXDUO_PTP
    set_attr(np.g_destination6, GTST_String, (ULONG)np_destination6);
#endif
#ifdef AMINETXDUO_IPV6
    set_static6_fields((BOOL)(cfg.ip6type == AMI_IP6TYPE_STATIC));
#else
    set_static6_fields(FALSE);
#endif
    fill_panel(NP_PANEL_TUNING);
    set_attr(np.g_mtu, GTIN_Number, cfg.mtu);
    set_attr(np.g_rxbuffer, GTIN_Number, cfg.rx_buffer);
    set_attr(np.g_iprequests, GTIN_Number, cfg.ip_requests);
    set_attr(np.g_arprequests, GTIN_Number, cfg.arp_requests);
    set_attr(np.g_writerequests, GTIN_Number, cfg.write_requests);
    set_status(wildcard ? "Starts at boot (wildcard)." : "Loaded.");
    end_fill(restore);
}

static BOOL get_cycle(struct Gadget *g, ULONG *value)
{
    struct TagItem tags[2];
    tags[0].ti_Tag = GTCY_Active; tags[0].ti_Data = (ULONG)value;
    tags[1].ti_Tag = TAG_DONE; tags[1].ti_Data = 0;
    return (BOOL)(GT_GetGadgetAttrsA(g, np.window, NULL, tags) != 0);
}

static BOOL parse_mac(const char *s)
{
    ULONG i;

    if (s == NULL) return FALSE;
    for (i = 0; i < AMI_CFG_MAC_SIZE; i++)
    {
        ULONG digit;
        if (i != 0 && (*s == ':' || *s == '-')) s++;
        for (digit = 0; digit < 2; digit++, s++)
            if (!( (*s >= '0' && *s <= '9') ||
                   (*s >= 'a' && *s <= 'f') ||
                   (*s >= 'A' && *s <= 'F') ))
                return FALSE;
    }
    return (BOOL)(*s == '\0');
}

#if defined(AMINETXDUO_PTP) && defined(AMINETXDUO_IPV6)
/* DESTINATION6 as config_parse.c reads it: not ::, not a group, and a zone
   names this interface. */
static BOOL destination6_ok(const char *text, const char *name)
{
    ULONG peer[AMI_CFG_IP6_WORDS];
    char zone[AMI_CFG_IP6_ZONE_LEN];

    return (BOOL)(ami_config_parse_ip6_zone(text, peer, NULL, zone,
                                            sizeof(zone)) &&
                  (peer[0] | peer[1] | peer[2] | peer[3]) != 0UL &&
                  (peer[0] & 0xFF000000UL) != 0xFF000000UL &&
                  (zone[0] == '\0' || tool_stricmp(zone, name) == 0));
}
#endif

static BOOL save_form(BOOL apply)
{
    char name[AMI_CFG_NAME_LEN], path[NP_PATH_LEN], resolved[AMI_CFG_PATH_LEN];
    char unit[12], priority[12], mtu[12], rxbuffer[12];
    char iprequests[12], arprequests[12], writerequests[12];
    char *old, *patched;
    ULONG oldlen = 0, newlen = 0, ipv4 = 0, ipv6 = 0;
    LONG pri = integer_value(np.g_priority);
    LONG mtu_n = integer_value(np.g_mtu);
    LONG rxbuffer_n = integer_value(np.g_rxbuffer);
    LONG iprequests_n = integer_value(np.g_iprequests);
    LONG arprequests_n = integer_value(np.g_arprequests);
    LONG writerequests_n = integer_value(np.g_writerequests);
    ULONG address, mask, gateway = 0;
#ifdef AMINETXDUO_PTP
    ULONG destination = 0;
#endif
#ifdef AMINETXDUO_IPV6
    ULONG parsed6[AMI_CFG_IP6_WORDS], prefix6;
#endif
    NpTextField *fields;
    BOOL existed, old_boot, wildcard, edited;
    ULONG i, field_count = 0;

    tool_copy_string(name, sizeof(name), string_value(np.g_name));
    if (!sane_name(name))
    {
        select_panel(NP_PANEL_GENERAL);
        requester("Name: letter or digit first, then letters, digits, . _ or -;\n"
                  "at most 15 characters.");
        return FALSE;
    }
    if (string_value(np.g_device)[0] == '\0')
    {
        select_panel(NP_PANEL_DEVICE);
        requester("No SANA-II device.");
        return FALSE;
    }
    if (integer_value(np.g_unit) < 0)
    {
        select_panel(NP_PANEL_DEVICE);
        requester("The device unit must not be negative.");
        return FALSE;
    }
    if (pri < -128 || pri > 127)
    {
        select_panel(NP_PANEL_GENERAL);
        requester("Priority must be -128 through 127.");
        return FALSE;
    }
    if (mtu_n < 0 || (mtu_n != 0 && mtu_n < 68) || rxbuffer_n < 0 ||
        iprequests_n < 0 || iprequests_n > AMI_CFG_READREQUESTS_MAX ||
        arprequests_n < 0 || arprequests_n > AMI_CFG_READREQUESTS_MAX ||
        writerequests_n < 0 || writerequests_n > AMI_CFG_WRITEREQUESTS_MAX)
    {
        select_panel(NP_PANEL_TUNING);
        requester("Tuning: 0 (automatic) or positive; MTU at least 68;\n"
                  "read queues at most 128; write queue within the build limit.");
        return FALSE;
    }
    if (string_value(np.g_hwaddress)[0] != '\0' &&
        !parse_mac(string_value(np.g_hwaddress)))
    {
        select_panel(NP_PANEL_DEVICE);
        requester("Hardware address must contain exactly six hexadecimal bytes.");
        return FALSE;
    }
    (VOID)get_cycle(np.g_ipv4, &ipv4);
#ifdef AMINETXDUO_IPV6
    (VOID)get_cycle(np.g_ipv6, &ipv6);
    if (ipv6 == AMI_IP6TYPE_STATIC)
    {
        prefix6 = 64;
        if (string_value(np.g_address6[0])[0] == '\0' ||
            !ami_config_parse_ip6(string_value(np.g_address6[0]), parsed6,
                                  &prefix6))
        {
            select_panel(NP_PANEL_IPV6);
            requester("Static IPv6 needs a valid first address, optionally followed by /prefix.");
            return FALSE;
        }
        if (string_value(np.g_address6[1])[0] != '\0')
        {
            prefix6 = 64;
            if (!ami_config_parse_ip6(string_value(np.g_address6[1]), parsed6,
                                      &prefix6))
            {
                select_panel(NP_PANEL_IPV6);
                requester("The second IPv6 address is not valid.");
                return FALSE;
            }
        }
        if (string_value(np.g_gateway6)[0] != '\0' &&
            !ami_config_parse_ip6(string_value(np.g_gateway6), parsed6, NULL))
        {
            select_panel(NP_PANEL_IPV6);
            requester("The IPv6 gateway is not valid.");
            return FALSE;
        }
#ifdef AMINETXDUO_PTP
        if (string_value(np.g_destination6)[0] != '\0' &&
            !destination6_ok(string_value(np.g_destination6), name))
        {
            select_panel(NP_PANEL_IPV6);
            requester("The IPv6 destination is not a valid peer address.");
            return FALSE;
        }
#endif
    }
#else
    (VOID)ipv6;
#endif
    if (ipv4 == AMI_IPTYPE_STATIC)
    {
        if (!ami_config_parse_ip(string_value(np.g_address), &address) ||
            address == 0 || !ami_config_parse_ip(string_value(np.g_netmask), &mask) ||
            mask == 0 || (((~mask) & ((~mask) + 1UL)) != 0))
        {
            select_panel(NP_PANEL_IPV4);
            requester("A static IPv4 interface needs a valid address and netmask.");
            return FALSE;
        }
        if (string_value(np.g_gateway)[0] != '\0' &&
            (!ami_config_parse_ip(string_value(np.g_gateway), &gateway) ||
             gateway == 0))
        {
            select_panel(NP_PANEL_IPV4);
            requester("The gateway is not a valid IPv4 address.");
            return FALSE;
        }
#ifdef AMINETXDUO_PTP
        if (string_value(np.g_destination)[0] != '\0' &&
            (!ami_config_parse_ip(string_value(np.g_destination),
                                  &destination) || destination == 0))
        {
            select_panel(NP_PANEL_IPV4);
            requester("The destination is not a valid IPv4 address.");
            return FALSE;
        }
#endif
        for (i = 0; i < NP_DNS_FIELDS; i++)
        {
            ULONG server;
            const char *text = string_value(np.g_dns[i]);

            if (text[0] != '\0' &&
                (!ami_config_parse_ip(text, &server) || server == 0))
            {
                select_panel(NP_PANEL_IPV4);
                requester("A DNS server is not a valid IPv4 address.");
                return FALSE;
            }
        }
        if (gateway != 0 && (gateway & mask) != (address & mask) &&
#ifdef AMINETXDUO_PTP
            gateway != destination &&
#endif
            !confirm("Gateway is outside this interface's network. Save anyway?",
                     "Save"))
            return FALSE;
    }

    decimal((ULONG)integer_value(np.g_unit), unit, sizeof(unit));
    signed_decimal(pri, priority, sizeof(priority));
    decimal((ULONG)mtu_n, mtu, sizeof(mtu));
    decimal((ULONG)rxbuffer_n, rxbuffer, sizeof(rxbuffer));
    decimal((ULONG)iprequests_n, iprequests, sizeof(iprequests));
    decimal((ULONG)arprequests_n, arprequests, sizeof(arprequests));
    decimal((ULONG)writerequests_n, writerequests, sizeof(writerequests));
    fields = (NpTextField *)ami_alloc(NP_SAVE_FIELDS * sizeof(*fields));
    if (fields == NULL)
    {
        requester("Not enough memory.");
        return FALSE;
    }
#define FIELD(key_, value_) do { \
    fields[field_count].key = (key_); \
    fields[field_count].value = (value_); \
    fields[field_count].seen = FALSE; \
    field_count++; \
} while (0)
    FIELD("DEVICE", string_value(np.g_device));
    FIELD("UNIT", unit);
    FIELD("CARD", string_value(np.g_card)[0] != '\0'
                  ? string_value(np.g_card) : NULL);
    FIELD("ID", string_value(np.g_id)[0] != '\0'
                ? string_value(np.g_id) : NULL);
    FIELD("CONFIGURE", ipv4 == AMI_IPTYPE_DHCP ? "DHCP" :
                       ipv4 == AMI_IPTYPE_LINKLOCAL ? "LINKLOCAL" :
                       ipv4 == AMI_IPTYPE_NONE ? "NONE" : "STATIC");
    FIELD("ADDRESS", ipv4 == AMI_IPTYPE_STATIC
                     ? string_value(np.g_address) : NULL);
    FIELD("NETMASK", ipv4 == AMI_IPTYPE_STATIC
                     ? string_value(np.g_netmask) : NULL);
    FIELD("GATEWAY", ipv4 == AMI_IPTYPE_STATIC && gateway != 0
                     ? string_value(np.g_gateway) : NULL);
#ifdef AMINETXDUO_PTP
    /* Unticked is the wire type's choice, which NO only repeats. */
    FIELD("POINTTOPOINT", checked(np.g_ptp) ? "YES" : NULL);
    FIELD("DESTINATION", ipv4 == AMI_IPTYPE_STATIC && destination != 0
                         ? string_value(np.g_destination) : NULL);
#endif
#ifdef AMINETXDUO_IPV6
    FIELD("CONFIGURE6", ipv6 == AMI_IP6TYPE_LINKLOCAL ? "LINKLOCAL" :
                        ipv6 == AMI_IP6TYPE_AUTO ? "AUTO" :
                        ipv6 == AMI_IP6TYPE_STATIC ? "STATIC" :
                        ipv6 == AMI_IP6TYPE_DHCP ? "DHCP" : "OFF");
    FIELD("ADDRESS6", ipv6 == AMI_IP6TYPE_STATIC
                      ? string_value(np.g_address6[0]) : NULL);
    FIELD("ADDRESS6", ipv6 == AMI_IP6TYPE_STATIC &&
                      string_value(np.g_address6[1])[0] != '\0'
                      ? string_value(np.g_address6[1]) : NULL);
    FIELD("GATEWAY6", ipv6 == AMI_IP6TYPE_STATIC &&
                      string_value(np.g_gateway6)[0] != '\0'
                      ? string_value(np.g_gateway6) : NULL);
#ifdef AMINETXDUO_PTP
    FIELD("DESTINATION6", ipv6 == AMI_IP6TYPE_STATIC &&
                          string_value(np.g_destination6)[0] != '\0'
                          ? string_value(np.g_destination6) : NULL);
#endif
#endif
    FIELD("MDNS", checked(np.g_mdns) ? "YES" : "NO");
    FIELD("PRIORITY", priority);
    FIELD("STATE", checked(np.g_state) ? "UP" : "DOWN");
    FIELD("HARDWAREADDRESS", string_value(np.g_hwaddress)[0] != '\0'
                              ? string_value(np.g_hwaddress) : NULL);
    FIELD("DOWNGOESOFFLINE", checked(np.g_down_offline) ? "YES" : NULL);
    FIELD("REQUIRESINITDELAY", checked(np.g_init_delay) ? "YES" : NULL);
    FIELD("FILTER", checked(np.g_promiscuous) ? "EVERYTHING" : NULL);
    FIELD("MTU", mtu_n != 0 ? mtu : NULL);
    FIELD("RXBUFFER", rxbuffer_n != 0 ? rxbuffer : NULL);
    FIELD("IPREQUESTS", iprequests_n != 0 ? iprequests : NULL);
    FIELD("ARPREQUESTS", arprequests_n != 0 ? arprequests : NULL);
    FIELD("WRITEREQUESTS", writerequests_n != 0 ? writerequests : NULL);
#undef FIELD

    tool_copy_string(path, sizeof(path),
        ami_cfg_resolve("DEVS:NetInterfaces", resolved, sizeof(resolved)));
    if (!ensure_dir(path))
    {
        ami_free(fields);
        requester("DEVS:NetInterfaces could not be created.");
        return FALSE;
    }
    tool_copy_string(path + text_len(path), sizeof(path) - text_len(path), "/");
    tool_copy_string(path + text_len(path), sizeof(path) - text_len(path), name);
    existed = tool_exists(path);
    /* AmigaDOS names ignore case: New "eth0" is the file "ETH0", and its
       form would replace that definition's settings. */
    if (existed && np.selected < 0)
    {
        ami_free(fields);
        select_panel(NP_PANEL_GENERAL);
        requester("An interface of this name already exists.");
        return FALSE;
    }
    old = read_file(path, &oldlen, (BOOL)!existed);
    /* Do not flatten an existing file merely because it became unreadable. */
    if (old == NULL && existed)
    {
        ami_free(fields);
        return FALSE;
    }
    if (old == NULL)
    {
        static const char heading[] =
            "# Network interface, written by AmiNetXDuo NetPrefs.\n"
            "# Unknown keywords and comments are preserved when edited.\n\n";
        oldlen = sizeof(heading) - 1;
        old = (char *)ami_alloc(oldlen + 1);
        if (old == NULL)
        {
            ami_free(fields);
            return FALSE;
        }
        for (i = 0; i <= oldlen; i++) old[i] = heading[i];
    }
    patched = patch_fields(old, oldlen, fields, field_count, &newlen);
    ami_free(fields);
    ami_free(old);
    if (patched == NULL)
    {
        requester("Not enough memory.");
        return FALSE;
    }
    if (!replace_file(path, patched, newlen))
    {
        ami_free(patched);
        requester("Interface file not replaced; old file kept.");
        return FALSE;
    }
    ami_free(patched);

    /* Name servers are the machine's, in name_resolution, as NetSetup and
       the Installer write them.  A fixed address supplies none (GitHub
       #308); leaving one for DHCP, the ones it needed are offered for
       removal so they do not outlive it. */
    edited = FALSE;
    for (i = 0; i < NP_DNS_FIELDS; i++)
        if (tool_stricmp(string_value(np.g_dns[i]), np_dns[i]) != 0)
            edited = TRUE;
    edited = (BOOL)(edited && ipv4 == AMI_IPTYPE_STATIC);
    if ((edited &&
         !write_dns(string_value(np.g_dns[0]), string_value(np.g_dns[1]),
                    FALSE)) ||
        (ipv4 == AMI_IPTYPE_DHCP && existed &&
         np.loaded_iptype == AMI_IPTYPE_STATIC && np_dns[0][0] != '\0' &&
         choose("DHCP supplies the name servers.\n"
                "Remove the ones in DEVS:Internet/name_resolution?",
                "Remove|Keep") &&
         !write_dns(NULL, NULL, TRUE)))
    {
        requester("Saved; DEVS:Internet/name_resolution unchanged.");
        return FALSE;
    }
    np.loaded_iptype = ipv4;
    load_dns();
    for (i = 0; i < NP_DNS_FIELDS; i++)
        set_page_attr(np.g_dns[i], NP_PANEL_IPV4, GTST_String,
                      (ULONG)np_dns[i]);

    old_boot = boot_state(name, &wildcard, NULL);
    if (old_boot != checked(np.g_boot) &&
        !set_boot_state(name, checked(np.g_boot), FALSE))
    {
        requester("Saved; boot setting unchanged.");
        return FALSE;
    }
    scan_interfaces();
    for (i = 0; i < np.count; i++)
    {
        if (tool_stricmp(np.names[i], name) == 0)
        {
            np.selected = (LONG)i;
            set_attr(np.g_interface, GTLV_Selected, i);
            set_name_locked(TRUE);
            break;
        }
    }

    if (apply)
    {
        if (existed) (VOID)run_command("RemoveNetInterface", name, TRUE);
        if (run_command("AddNetInterface", name, TRUE) != 0)
        {
            requester("Saved; AddNetInterface failed.");
            return FALSE;
        }
        set_status(edited && dns_pending()
                   ? "Saved and restarted; DNS at the next start."
                   : "Saved and restarted.");
    }
    else
        set_status(edited && dns_pending() ? "Saved; DNS at the next start."
                                           : "Saved.");
    return TRUE;
}

static BOOL parked_path_for(const char *path, char *parked, ULONG parked_len)
{
    ULONG number;

    tool_copy_string(parked, parked_len, path);
    tool_copy_string(parked + text_len(parked), parked_len - text_len(parked),
                     ".disabled.info");
    if (!tool_exists(parked)) return TRUE;

    for (number = 1; number < 1000; number++)
    {
        char digits[12];
        tool_copy_string(parked, parked_len, path);
        tool_copy_string(parked + text_len(parked),
                         parked_len - text_len(parked), ".disabled.");
        decimal(number, digits, sizeof(digits));
        tool_copy_string(parked + text_len(parked),
                         parked_len - text_len(parked), digits);
        tool_copy_string(parked + text_len(parked),
                         parked_len - text_len(parked), ".info");
        if (!tool_exists(parked)) return TRUE;
    }
    return FALSE;
}

static VOID restore_live_interface(const char *name, LONG prior_state)
{
    LONG current;
    const char *command = NULL;

    if (run_command("AddNetInterface", name, TRUE) != 0)
    {
        requester("Definition restored; AddNetInterface failed.");
        return;
    }

    current = live_state_of(name);
    if (prior_state == NP_LIVE_ONLINE && current == NP_LIVE_OFFLINE)
        command = "Online";
    else if (prior_state == NP_LIVE_OFFLINE && current == NP_LIVE_ONLINE)
        command = "Offline";
    if (command != NULL && run_command(command, name, FALSE) != 0)
        requester("Definition restored; previous online state not restored.");
}

static VOID remove_form(VOID)
{
    char name[AMI_CFG_NAME_LEN], path[NP_PATH_LEN], parked[NP_PATH_LEN];
    char resolved[AMI_CFG_PATH_LEN];
    BOOL boot_enabled, exact;
    BOOL detached = FALSE;
    LONG prior_state;

    tool_copy_string(name, sizeof(name), string_value(np.g_name));
    if (!sane_name(name)) return;
    tool_copy_string(path, sizeof(path),
                     ami_cfg_resolve("DEVS:NetInterfaces", resolved, sizeof(resolved)));
    tool_copy_string(path + text_len(path), sizeof(path) - text_len(path), "/");
    tool_copy_string(path + text_len(path), sizeof(path) - text_len(path), name);
    if (!tool_exists(path))
    {
        requester("Interface not saved.");
        return;
    }
    if (!parked_path_for(path, parked, sizeof(parked)))
    {
        requester("Too many .disabled backups for this interface.");
        return;
    }
    if (!confirm("Remove this interface?\n"
                 "It is taken offline and kept as a .disabled backup.",
                 "Remove")) return;
    if (!query_boot_state(name, &boot_enabled, NULL, &exact)) return;

    prior_state = live_state_of(name);
    if (prior_state == NP_LIVE_UNAVAILABLE ||
        prior_state == NP_LIVE_UNKNOWN || prior_state == NP_LIVE_NOT_SAVED)
    {
        requester("Live interface state unknown; nothing changed.");
        return;
    }
    if (prior_state == NP_LIVE_ONLINE || prior_state == NP_LIVE_OFFLINE)
    {
        if (run_command("RemoveNetInterface", name, TRUE) != 0)
        {
            requester("RemoveNetInterface failed; nothing changed.");
            return;
        }
        detached = TRUE;
    }

    if (!Rename((CONST_STRPTR)path, (CONST_STRPTR)parked))
    {
        if (detached) restore_live_interface(name, prior_state);
        requester("The interface could not be parked; its definition was kept.");
        return;
    }

    /* A wildcard is policy for the whole drawer and must remain untouched.
       Only an active, exact line for this definition needs changing. */
    if (boot_enabled && exact && !set_boot_state(name, FALSE, TRUE))
    {
        if (!Rename((CONST_STRPTR)parked, (CONST_STRPTR)path))
        {
            requester("Boot setting unchanged; definition not restored;\n"
                      ".disabled backup intact.");
            return;
        }
        if (detached) restore_live_interface(name, prior_state);
        return;
    }
    scan_interfaces();
    set_attr(np.g_interface, GTLV_Selected, (ULONG)~0UL);
    clear_form();
    set_status("Removed (.disabled backup kept).");
}

static LONG live_state_of(const char *name)
{
    NetStatusHeader    *answer;
    NetStatusInterface *entries;
    struct Library     *base;
    ULONG               size;
    LONG                count;
    LONG                i;
    LONG                state = NP_LIVE_NOT_ADDED;

    if (!sane_name(name)) return NP_LIVE_NOT_SAVED;
    if (!tool_stack_library_running()) return NP_LIVE_STACK_STOPPED;

    base = tool_netstatus_open(TRUE);
    if (base == NULL) return NP_LIVE_UNAVAILABLE;

    size = sizeof(NetStatusHeader) +
           (ULONG)NX_MAX_PHYSICAL_INTERFACES * sizeof(NetStatusInterface);
    answer = (NetStatusHeader *)ami_alloc(size);
    if (answer == NULL)
    {
        tool_netstatus_close(base);
        return NP_LIVE_UNAVAILABLE;
    }

    count = tool_netstatus_query(base, NETSTATUS_INTERFACES, answer, size,
                                 sizeof(NetStatusInterface));
    if (count < 0)
        state = NP_LIVE_UNAVAILABLE;
    else
    {
        entries = (NetStatusInterface *)NETSTATUS_ENTRIES(answer);
        for (i = 0;
             i < count && i < (LONG)NX_MAX_PHYSICAL_INTERFACES;
             i++)
        {
            if (!(entries[i].nsi_Flags & NETSTATUS_IF_NAMED) ||
                tool_stricmp(entries[i].nsi_Name, name) != 0)
                continue;
            state = (entries[i].nsi_Flags & NETSTATUS_IF_LINKUP)
                  ? NP_LIVE_ONLINE : NP_LIVE_OFFLINE;
            break;
        }
    }

    ami_free(answer);
    tool_netstatus_close(base);
    return state;
}

static VOID update_live_state(VOID)
{
    struct Gadget *action;
    LONG state;

    if (np.window == NULL) return;
    state = live_state_of(string_value(np.g_name));
    if (state == np.live_state) return;

    np.live_state = state;
    set_attr(np.g_live_status, GTTX_Text, (ULONG)np_live_labels[state]);
    action = state == NP_LIVE_ONLINE ? np.g_live_offline : np.g_live_online;
    if (action != np.g_live_action)
    {
        if (np.g_live_action != NULL)
        {
            (VOID)RemoveGList(np.window, np.g_live_action, 1);
            np.g_live_action->NextGadget = NULL;
        }
        np.g_live_action = action;
        (VOID)AddGList(np.window, action, (UWORD)-1, 1, NULL);
    }
    set_attr(action, GA_Disabled,
             (ULONG)(state != NP_LIVE_OFFLINE && state != NP_LIVE_ONLINE));
    RefreshGList(action, np.window, NULL, 1);
}

/* GadTools label placement for each NP_PLACE_*. */
static const ULONG place_flags[] =
{
    [NP_PLACE_NONE]  = 0,
    [NP_PLACE_LEFT]  = PLACETEXT_LEFT,
    [NP_PLACE_RIGHT] = PLACETEXT_RIGHT,
    [NP_PLACE_ABOVE] = PLACETEXT_ABOVE,
    [NP_PLACE_IN]    = PLACETEXT_IN
};

static struct Gadget *add_gadget(ULONG kind, struct Gadget *previous,
                                 UWORD id, WORD x, WORD y, WORD w, WORD h,
                                 const char *label, ULONG flags,
                                 struct TagItem *tags)
{
    struct NewGadget ng;
    ng.ng_LeftEdge = x; ng.ng_TopEdge = y;
    ng.ng_Width = w; ng.ng_Height = h;
    ng.ng_GadgetText = (STRPTR)label;
    ng.ng_TextAttr = np.text_attr;
    ng.ng_GadgetID = id; ng.ng_Flags = flags;
    ng.ng_VisualInfo = np.visual; ng.ng_UserData = NULL;
    return CreateGadgetA(kind, previous, &ng, tags);
}

static LONG gadget_count(struct Gadget *g)
{
    LONG count = 0;

    while (g != NULL)
    {
        count++;
        g = g->NextGadget;
    }
    return count;
}

static VOID detach_panel(ULONG which)
{
    struct Gadget *tail;
    LONG i;

    if (np.window == NULL || which >= NP_PANEL_COUNT) return;
    if (which == NP_PANEL_DEVICE && np.g_device_browse != NULL)
    {
        (VOID)RemoveGList(np.window, np.g_device_browse, 1);
        np.g_device_browse->NextGadget = NULL;
    }
    (VOID)RemoveGList(np.window, np.panel_gadgets[which],
                     np.panel_gadget_count[which]);

    /* The list is allocated and freed independently.  Restore that ownership
       boundary even on Intuition versions which retain the old successor in
       the removed tail's NextGadget link. */
    tail = np.panel_gadgets[which];
    for (i = 1; tail != NULL && i < np.panel_gadget_count[which]; i++)
        tail = tail->NextGadget;
    if (tail != NULL) tail->NextGadget = NULL;
}

/* A compact file glyph drawn with the screen's own text pen.  The OS 3.1
 * machine has no button.gadget/BAG_POPFILE, so keep the picker self-contained
 * and palette-aware rather than depending on a class file or a fixed bitmap. */
static VOID draw_device_browse_icon(VOID)
{
    const NpBox *b = &np.layout.box[NP_L_DEVICE_BROWSE];
    struct RastPort *rp;
    BYTE old_fg, old_mode;
    WORD x, y;

    if (np.window == NULL || np.g_device_browse == NULL ||
        np.browse_draw_info == NULL || np.active_panel != NP_PANEL_DEVICE)
        return;

    rp = np.window->RPort;
    old_fg = rp->FgPen;
    old_mode = rp->DrawMode;
    x = (WORD)(b->x + (b->w - 12) / 2);
    y = (WORD)(b->y + (b->h - 11) / 2);
    SetAPen(rp, np.browse_draw_info->dri_Pens[TEXTPEN]);
    SetDrMd(rp, JAM1);
    Move(rp, x, y);
    Draw(rp, x + 7, y);
    Draw(rp, x + 11, y + 4);
    Draw(rp, x + 11, y + 10);
    Draw(rp, x, y + 10);
    Draw(rp, x, y);
    Move(rp, x + 7, y);
    Draw(rp, x + 7, y + 4);
    Draw(rp, x + 11, y + 4);
    Move(rp, x + 2, y + 6);
    Draw(rp, x + 9, y + 6);
    Move(rp, x + 2, y + 8);
    Draw(rp, x + 8, y + 8);
    SetAPen(rp, (ULONG)(UBYTE)old_fg);
    SetDrMd(rp, (ULONG)(UBYTE)old_mode);
}

/* GadTools has no page gadget.  The common controls and each page therefore
 * have separate gadget lists; show_panel() removes one list and attaches the
 * next.  The recessed panel and separator are window decoration and must be
 * restored after Intuition refreshes the window. */
static VOID draw_layout(VOID)
{
    const NpLayout *lay = &np.layout;
    struct DrawInfo *dri;
    struct RastPort *rp;
    struct TextFont *old_font;
    struct TagItem tags[3];
    BYTE old_fg, old_bg, old_mode;

    if (np.window == NULL) return;
    rp = np.window->RPort;
    old_fg = rp->FgPen;
    old_bg = rp->BgPen;
    old_mode = rp->DrawMode;
    old_font = rp->Font;
    tags[0].ti_Tag = GT_VisualInfo;
    tags[0].ti_Data = (ULONG)np.visual;
    tags[1].ti_Tag = GTBB_Recessed;
    tags[1].ti_Data = TRUE;
    tags[2].ti_Tag = TAG_DONE;
    tags[2].ti_Data = 0;

    DrawBevelBoxA(rp, lay->bevel.x, lay->bevel.y, lay->bevel.w,
                  lay->bevel.h, tags);

    /* A two-pixel shadow/shine pair is a proper recessed separator.  A
       two-pixel bevel box collapses to one visible edge on classic GadTools. */
    dri = GetScreenDrawInfo(np.screen);
    if (dri != NULL)
    {
        SetAPen(rp, dri->dri_Pens[SHADOWPEN]);
        Move(rp, lay->sep_x, lay->sep_top);
        Draw(rp, lay->sep_x, lay->sep_bottom);
        SetAPen(rp, dri->dri_Pens[SHINEPEN]);
        Move(rp, lay->sep_x + 1, lay->sep_top);
        Draw(rp, lay->sep_x + 1, lay->sep_bottom);
        if (np.active_panel == NP_PANEL_TUNING)
        {
            const char *note = np_items[NP_L_NOTE].label;

            SetAPen(rp, dri->dri_Pens[TEXTPEN]);
            SetDrMd(rp, JAM1);
            SetFont(rp, np.font);
            Move(rp, lay->box[NP_L_NOTE].x,
                 lay->box[NP_L_NOTE].y + np.font->tf_Baseline);
            Text(rp, (CONST_STRPTR)note, text_len(note));
        }
        FreeScreenDrawInfo(np.screen, dri);
    }
    SetAPen(rp, (ULONG)(UBYTE)old_fg);
    SetBPen(rp, (ULONG)(UBYTE)old_bg);
    SetDrMd(rp, (ULONG)(UBYTE)old_mode);
    SetFont(rp, old_font);
    draw_device_browse_icon();
}

static VOID show_panel(ULONG which)
{
    struct RastPort *rp;

    if (np.window == NULL || which >= NP_PANEL_COUNT ||
        which == np.active_panel) return;
    if (np.active_panel < NP_PANEL_COUNT)
        detach_panel(np.active_panel);

    rp = np.window->RPort;
    SetAPen(rp, rp->BgPen);
    RectFill(rp, np.layout.bevel.x, np.layout.bevel.y,
             np.layout.bevel.x + np.layout.bevel.w - 1,
             np.layout.bevel.y + np.layout.bevel.h - 1);
    np.active_panel = which;
    /* Save & Start starts an interface: nothing to start on Updates. */
    if (np.g_apply != NULL)
    {
        struct TagItem t[2];

        t[0].ti_Tag = GA_Disabled;
        t[0].ti_Data = (ULONG)(which == NP_PANEL_UPDATES);
        t[1].ti_Tag = TAG_DONE;
        t[1].ti_Data = 0;
        GT_SetGadgetAttrsA(np.g_apply, np.window, NULL, t);
    }
    draw_layout();
    (VOID)AddGList(np.window, np.panel_gadgets[which], (UWORD)-1,
                   np.panel_gadget_count[which], NULL);
    RefreshGList(np.panel_gadgets[which], np.window, NULL,
                 np.panel_gadget_count[which]);
    if (which == NP_PANEL_DEVICE && np.g_device_browse != NULL)
    {
        (VOID)AddGList(np.window, np.g_device_browse, (UWORD)-1, 1, NULL);
        RefreshGList(np.g_device_browse, np.window, NULL, 1);
        draw_device_browse_icon();
    }
}

static VOID select_panel(ULONG which)
{
    if (which >= NP_PANEL_COUNT) return;
    set_attr(np.g_panel, GTCY_Active, which);
    show_panel(which);
}

static struct TextAttr topaz8 =
{
    (STRPTR)"topaz.font", 8, FS_NORMAL, FPF_ROMFONT
};

static int measure_text(void *ctx, const char *text, int len)
{
    return (int)TextLength((struct RastPort *)ctx, (CONST_STRPTR)text,
                           (ULONG)len);
}

/* Lays the window out in ta.  On success the font stays open in np.font. */
static BOOL layout_in(struct TextAttr *ta)
{
    struct Screen *s = np.screen;
    struct TextFont *font;
    struct RastPort rp;
    NpFont metrics;
    int max_w, max_h;

    font = OpenFont(ta);
    if (font == NULL) return FALSE;
    InitRastPort(&rp);
    SetFont(&rp, font);
    metrics.height = font->tf_YSize;
    metrics.baseline = font->tf_Baseline;
    metrics.measure = measure_text;
    metrics.ctx = &rp;

    /* The title bar is in the screen font whatever the gadgets use. */
    max_w = s->Width - s->WBorLeft - s->WBorRight;
    max_h = s->Height - s->WBorTop - s->Font->ta_YSize - 1 - s->WBorBottom;
    if (!np_layout(&metrics, max_w, max_h, &np.layout))
    {
        CloseFont(font);
        return FALSE;
    }
    np.font = font;
    np.text_attr = ta;
    return TRUE;
}

/* A ROM BOOPSI class supplies the button frame on Kickstart 2+. */
static VOID make_device_browse(VOID)
{
    const NpBox *b = &np.layout.box[NP_L_DEVICE_BROWSE];
    struct TagItem frame[4], button[9];

    np.browse_draw_info = GetScreenDrawInfo(np.screen);
    if (np.browse_draw_info == NULL) return;

    frame[0].ti_Tag = IA_FrameType; frame[0].ti_Data = FRAME_BUTTON;
    frame[1].ti_Tag = IA_Width;     frame[1].ti_Data = (ULONG)b->w;
    frame[2].ti_Tag = IA_Height;    frame[2].ti_Data = (ULONG)b->h;
    frame[3].ti_Tag = TAG_DONE;     frame[3].ti_Data = 0;
    np.browse_frame = NewObjectA(NULL, FRAMEICLASS, frame);
    if (np.browse_frame == NULL) return;

    button[0].ti_Tag = GA_Left;       button[0].ti_Data = (ULONG)b->x;
    button[1].ti_Tag = GA_Top;        button[1].ti_Data = (ULONG)b->y;
    button[2].ti_Tag = GA_Width;      button[2].ti_Data = (ULONG)b->w;
    button[3].ti_Tag = GA_Height;     button[3].ti_Data = (ULONG)b->h;
    button[4].ti_Tag = GA_ID;         button[4].ti_Data = GID_DEVICE_BROWSE;
    button[5].ti_Tag = GA_RelVerify;  button[5].ti_Data = TRUE;
    button[6].ti_Tag = GA_Image;
    button[6].ti_Data = (ULONG)np.browse_frame;
    button[7].ti_Tag = GA_DrawInfo;
    button[7].ti_Data = (ULONG)np.browse_draw_info;
    button[8].ti_Tag = TAG_DONE;     button[8].ti_Data = 0;
    np.g_device_browse = (struct Gadget *)NewObjectA(NULL, FRBUTTONCLASS,
                                                      button);
}

static BOOL make_window(VOID)
{
    const NpLayout *lay = &np.layout;
    struct Gadget *context, *g;
    struct TagItem tags[5];
    struct TagItem win[12];
    ULONG i;
    WORD width, height;

    np.screen = LockPubScreen(NULL);
    if (np.screen == NULL) return FALSE;
    /* A font too large for the screen falls back to topaz 8, which fits the
       stock 640x200 NTSC Workbench. */
    if (!layout_in(np.screen->Font) && !layout_in(&topaz8)) return FALSE;
    make_device_browse();
    np.visual = GetVisualInfoA(np.screen, NULL);
    if (np.visual == NULL) return FALSE;
    context = CreateContext(&np.gadgets);
    if (context == NULL) return FALSE;
    g = context;

#define TAG1(a,b) do { tags[0].ti_Tag=(a); tags[0].ti_Data=(ULONG)(b); \
    tags[1].ti_Tag=TAG_DONE; tags[1].ti_Data=0; } while (0)
#define CHECK(b) do { tags[0].ti_Tag=GTCB_Checked; tags[0].ti_Data=(b); \
    tags[1].ti_Tag=GTCB_Scaled; tags[1].ti_Data=TRUE; \
    tags[2].ti_Tag=TAG_DONE; tags[2].ti_Data=0; } while (0)
#define TEXTBOX(t,j) do { tags[0].ti_Tag=GTTX_Text; tags[0].ti_Data=(ULONG)(t); \
    tags[1].ti_Tag=GTTX_Border; tags[1].ti_Data=TRUE; \
    tags[2].ti_Tag=GTTX_Clipped; tags[2].ti_Data=TRUE; \
    tags[3].ti_Tag=GTTX_Justification; tags[3].ti_Data=(j); \
    tags[4].ti_Tag=TAG_DONE; tags[4].ti_Data=0; } while (0)
#define CYCLE(labels,active) do { \
    tags[0].ti_Tag=GTCY_Labels; tags[0].ti_Data=(ULONG)(labels); \
    tags[1].ti_Tag=GTCY_Active; tags[1].ti_Data=(active); \
    tags[2].ti_Tag=TAG_DONE; tags[2].ti_Data=0; } while (0)
/* Geometry and label both come from the layout's item table. */
#define ADD(var,kind,id,item,label) do { \
    const NpBox *b_ = &lay->box[item]; \
    (var)=add_gadget((kind),g,(id),(WORD)b_->x,(WORD)b_->y,(WORD)b_->w, \
                     (WORD)b_->h,(label),place_flags[np_items[item].place], \
                     tags); \
    if ((var)==NULL) { return FALSE; } \
    g=(var); \
} while (0)
#define ITEM(var,kind,id,item) ADD(var,kind,id,item,np_items[item].label)

    tags[0].ti_Tag=GTLV_Labels; tags[0].ti_Data=(ULONG)&np.interface_list;
    tags[1].ti_Tag=GTLV_Selected;
    tags[1].ti_Data=np.count != 0 ? 0 : (ULONG)~0UL;
    tags[2].ti_Tag=GTLV_ScrollWidth; tags[2].ti_Data=16;
    /* Without it GadTools highlights a clicked item only while the button is
       down, and the list never shows which definition the form holds. */
    tags[3].ti_Tag=GTLV_ShowSelected; tags[3].ti_Data=0;
    tags[4].ti_Tag=TAG_DONE; tags[4].ti_Data=0;
    ITEM(np.g_interface,LISTVIEW_KIND,GID_INTERFACE,NP_L_INTERFACE);
    TAG1(TAG_DONE, 0);
    ITEM(g,BUTTON_KIND,GID_NEW,NP_L_NEW);
    ITEM(g,BUTTON_KIND,GID_REMOVE,NP_L_REMOVE);
    CYCLE(np_panel_labels, NP_PANEL_GENERAL);
    ITEM(np.g_panel,CYCLE_KIND,GID_PANEL,NP_L_PANEL);
    TEXTBOX("Loading definitions...", GTJ_LEFT);
    ITEM(np.g_status,TEXT_KIND,GID_STATUS,NP_L_STATUS);
    TAG1(TAG_DONE, 0);
    ITEM(g,BUTTON_KIND,GID_SAVE,NP_L_SAVE);
    ITEM(np.g_apply,BUTTON_KIND,GID_APPLY,NP_L_APPLY);
    /* The state is text, not a control: with a border it read as a second
       button beside the action. */
    TEXTBOX(np_live_labels[NP_LIVE_UNAVAILABLE], GTJ_RIGHT);
    tags[1].ti_Data = FALSE;
    ITEM(np.g_live_status,TEXT_KIND,0,NP_L_LIVE_STATUS);
    TAG1(TAG_DONE, 0);
    ITEM(g,BUTTON_KIND,GID_CLOSE,NP_L_CLOSE);

    /* General page. */
    context = CreateContext(&np.panel_gadgets[NP_PANEL_GENERAL]);
    if (context == NULL) return FALSE;
    g = context;
    TAG1(GTST_MaxChars, AMI_CFG_NAME_LEN - 1);
    ITEM(np.g_name,STRING_KIND,GID_NAME,NP_L_NAME);
    TAG1(GTST_MaxChars, AMI_CFG_NAME_LEN - 1);
    ITEM(np.g_id,STRING_KIND,GID_ID,NP_L_ID);
    TAG1(GTIN_MaxChars, 4);
    ITEM(np.g_priority,INTEGER_KIND,GID_PRIORITY,NP_L_PRIORITY);
    CHECK(TRUE);
    ITEM(np.g_state,CHECKBOX_KIND,GID_STATE,NP_L_STATE);
    CHECK(FALSE);
    ITEM(np.g_boot,CHECKBOX_KIND,GID_BOOT,NP_L_BOOT);
    ITEM(np.g_mdns,CHECKBOX_KIND,GID_MDNS,NP_L_MDNS);
#ifdef AMINETXDUO_PTP
    ITEM(np.g_ptp,CHECKBOX_KIND,GID_PTP,NP_L_PTP);
#endif

    /* IPv4 page. */
    context = CreateContext(&np.panel_gadgets[NP_PANEL_IPV4]);
    if (context == NULL) return FALSE;
    g = context;
    CYCLE(np_ipv4_labels, AMI_IPTYPE_DHCP);
    ITEM(np.g_ipv4,CYCLE_KIND,GID_IPV4,NP_L_IPV4);
    TAG1(GTST_MaxChars, 15);
    ITEM(np.g_address,STRING_KIND,GID_ADDRESS,NP_L_ADDRESS);
    TAG1(GTST_MaxChars, 15);
    ITEM(np.g_netmask,STRING_KIND,GID_NETMASK,NP_L_NETMASK);
    TAG1(GTST_MaxChars, 15);
    ITEM(np.g_gateway,STRING_KIND,GID_GATEWAY,NP_L_GATEWAY);
    for (i = 0; i < NP_DNS_FIELDS; i++)
    {
        TAG1(GTST_MaxChars, 15);
        ITEM(np.g_dns[i],STRING_KIND,GID_DNS_1 + i,NP_L_DNS_1 + i);
    }
#ifdef AMINETXDUO_PTP
    TAG1(GTST_MaxChars, 15);
    ITEM(np.g_destination,STRING_KIND,GID_DESTINATION,NP_L_DESTINATION);
#endif

    /* IPv6 page. */
    context = CreateContext(&np.panel_gadgets[NP_PANEL_IPV6]);
    if (context == NULL) return FALSE;
    g = context;
    CYCLE(np_ipv6_labels, AMI_IP6TYPE_AUTO);
    ITEM(np.g_ipv6,CYCLE_KIND,GID_IPV6,NP_L_IPV6);
#ifdef AMINETXDUO_PTP
    TAG1(GTST_MaxChars, AMI_CFG_IP6_ZONE_STRLEN - 1);
    ITEM(np.g_destination6,STRING_KIND,GID_DESTINATION6,NP_L_DESTINATION6);
#endif
    TAG1(GTST_MaxChars, AMI_CFG_IP6_STRLEN + 3);
    ITEM(np.g_address6[0],STRING_KIND,GID_ADDRESS6_1,NP_L_ADDRESS6_1);
    TAG1(GTST_MaxChars, AMI_CFG_IP6_STRLEN + 3);
    ITEM(np.g_address6[1],STRING_KIND,GID_ADDRESS6_2,NP_L_ADDRESS6_2);
    TAG1(GTST_MaxChars, AMI_CFG_IP6_STRLEN - 1);
    ITEM(np.g_gateway6,STRING_KIND,GID_GATEWAY6,NP_L_GATEWAY6);

    /* Device page. */
    context = CreateContext(&np.panel_gadgets[NP_PANEL_DEVICE]);
    if (context == NULL) return FALSE;
    g = context;
    TAG1(GTST_MaxChars, AMI_CFG_PATH_LEN - 1);
    ITEM(np.g_device,STRING_KIND,GID_DEVICE,NP_L_DEVICE);
    TAG1(GTIN_MaxChars, 3);
    ITEM(np.g_unit,INTEGER_KIND,GID_UNIT,NP_L_UNIT);
    TAG1(GTST_MaxChars, AMI_CFG_NAME_LEN - 1);
    ITEM(np.g_card,STRING_KIND,GID_CARD,NP_L_CARD);
    TAG1(GTST_MaxChars, 17);
    ITEM(np.g_hwaddress,STRING_KIND,GID_HWADDRESS,NP_L_HWADDRESS);
    CHECK(FALSE);
    ITEM(np.g_down_offline,CHECKBOX_KIND,GID_DOWN_OFFLINE,NP_L_DOWN_OFFLINE);
    ITEM(np.g_init_delay,CHECKBOX_KIND,GID_INIT_DELAY,NP_L_INIT_DELAY);
    ITEM(np.g_promiscuous,CHECKBOX_KIND,GID_PROMISCUOUS,NP_L_PROMISCUOUS);

    /* Tuning page. Zero means automatic for every value. */
    context = CreateContext(&np.panel_gadgets[NP_PANEL_TUNING]);
    if (context == NULL) return FALSE;
    g = context;
    TAG1(GTIN_MaxChars, 6);
    ITEM(np.g_mtu,INTEGER_KIND,GID_MTU,NP_L_MTU);
    TAG1(GTIN_MaxChars, 10);
    ITEM(np.g_rxbuffer,INTEGER_KIND,GID_RXBUFFER,NP_L_RXBUFFER);
    TAG1(GTIN_MaxChars, 3);
    ITEM(np.g_iprequests,INTEGER_KIND,GID_IPREQUESTS,NP_L_IPREQUESTS);
    TAG1(GTIN_MaxChars, 3);
    ITEM(np.g_arprequests,INTEGER_KIND,GID_ARPREQUESTS,NP_L_ARPREQUESTS);
    TAG1(GTIN_MaxChars, 3);
    ITEM(np.g_writerequests,INTEGER_KIND,GID_WRITEREQUESTS,NP_L_WRITEREQUESTS);

    /* Updates page: not an interface's, the updater's settings. */
    context = CreateContext(&np.panel_gadgets[NP_PANEL_UPDATES]);
    if (context == NULL) return FALSE;
    g = context;
    CHECK(np_upd_auto);
    ITEM(np.g_upd_auto,CHECKBOX_KIND,GID_UPD_AUTO,NP_L_UPD_AUTO);
    CYCLE(np_channel_labels, np_upd_channel);
    ITEM(np.g_upd_channel,CYCLE_KIND,GID_UPD_CHANNEL,NP_L_UPD_CHANNEL);
    TAG1(TAG_DONE, 0);
    ITEM(g,BUTTON_KIND,GID_UPD_USE,NP_L_UPD_USE);
    ITEM(g,BUTTON_KIND,GID_UPD_CHECK,NP_L_UPD_CHECK);

    for (i = 0; i < NP_PANEL_COUNT; i++)
        np.panel_gadget_count[i] = gadget_count(np.panel_gadgets[i]);

    /* BUTTON_KIND has no supported tag for changing its caption.  Keep the
       two contextual actions as separate one-gadget lists and attach only
       the one whose label describes the operation currently available. */
    context = CreateContext(&np.live_online_gadgets);
    if (context == NULL) return FALSE;
    g = context;
    TAG1(GA_Disabled, TRUE);
    ADD(np.g_live_online,BUTTON_KIND,GID_LIVE_ACTION,NP_L_LIVE_ACTION,
        np_action_labels[0]);
    context = CreateContext(&np.live_offline_gadgets);
    if (context == NULL) return FALSE;
    g = context;
    TAG1(GA_Disabled, TRUE);
    ADD(np.g_live_offline,BUTTON_KIND,GID_LIVE_ACTION,NP_L_LIVE_ACTION,
        np_action_labels[1]);

#undef ITEM
#undef ADD
#undef CYCLE
#undef TEXTBOX
#undef CHECK
#undef TAG1

    /* Inner size, so a taller title bar does not eat the layout. */
    width = (WORD)(lay->inner_w + np.screen->WBorLeft + np.screen->WBorRight);
    height = (WORD)(lay->inner_h + np.screen->WBorTop +
                    np.screen->Font->ta_YSize + 1 + np.screen->WBorBottom);
    win[0].ti_Tag=WA_Left; win[0].ti_Data=(np.screen->Width-width)/2;
    win[1].ti_Tag=WA_Top; win[1].ti_Data=(np.screen->Height-height)/2;
    win[2].ti_Tag=WA_InnerWidth; win[2].ti_Data=lay->inner_w;
    win[3].ti_Tag=WA_InnerHeight; win[3].ti_Data=lay->inner_h;
    win[4].ti_Tag=WA_Title; win[4].ti_Data=(ULONG)"AmiNetXDuo Network Preferences";
    win[5].ti_Tag=WA_IDCMP; win[5].ti_Data=IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW|
        BUTTONIDCMP|CHECKBOXIDCMP|CYCLEIDCMP|STRINGIDCMP|LISTVIEWIDCMP|
        IDCMP_INTUITICKS;
    win[6].ti_Tag=WA_Flags; win[6].ti_Data=WFLG_DRAGBAR|WFLG_DEPTHGADGET|
        WFLG_CLOSEGADGET|WFLG_ACTIVATE|WFLG_SMART_REFRESH|WFLG_GIMMEZEROZERO;
    win[7].ti_Tag=WA_Gadgets; win[7].ti_Data=(ULONG)np.gadgets;
    win[8].ti_Tag=WA_PubScreen; win[8].ti_Data=(ULONG)np.screen;
    win[9].ti_Tag=WA_AutoAdjust; win[9].ti_Data=TRUE;
    win[10].ti_Tag=TAG_DONE; win[10].ti_Data=0;
    np.window = OpenWindowTagList(NULL, win);
    if (np.window == NULL) return FALSE;
    GT_RefreshWindow(np.window, NULL);
    np.active_panel = NP_PANEL_COUNT;
    show_panel(NP_PANEL_GENERAL);
    return TRUE;
}

static VOID close_ui(VOID)
{
    if (np.window != NULL && np.active_panel < NP_PANEL_COUNT)
        detach_panel(np.active_panel);
    if (np.window != NULL && np.g_live_action != NULL)
    {
        (VOID)RemoveGList(np.window, np.g_live_action, 1);
        np.g_live_action->NextGadget = NULL;
    }
    if (np.window != NULL) CloseWindow(np.window);
    np.window = NULL;
    if (np.gadgets != NULL) FreeGadgets(np.gadgets);
    np.gadgets = NULL;
    {
        ULONG i;
        for (i = 0; i < NP_PANEL_COUNT; i++)
        {
            if (np.panel_gadgets[i] != NULL) FreeGadgets(np.panel_gadgets[i]);
            np.panel_gadgets[i] = NULL;
        }
    }
    if (np.live_online_gadgets != NULL) FreeGadgets(np.live_online_gadgets);
    np.live_online_gadgets = NULL;
    if (np.live_offline_gadgets != NULL) FreeGadgets(np.live_offline_gadgets);
    np.live_offline_gadgets = NULL;
    if (np.g_device_browse != NULL) DisposeObject(np.g_device_browse);
    np.g_device_browse = NULL;
    if (np.browse_frame != NULL) DisposeObject(np.browse_frame);
    np.browse_frame = NULL;
    if (np.browse_draw_info != NULL)
        FreeScreenDrawInfo(np.screen, np.browse_draw_info);
    np.browse_draw_info = NULL;
    np.g_live_action = NULL;
    if (np.visual != NULL) FreeVisualInfo(np.visual);
    np.visual = NULL;
    if (np.font != NULL) CloseFont(np.font);
    np.font = NULL;
    np.text_attr = NULL;
    if (np.screen != NULL) UnlockPubScreen(NULL, np.screen);
    np.screen = NULL;
}

static VOID event_loop(VOID)
{
    BOOL done = FALSE;
    UWORD ticks = 0;

    while (!done)
    {
        struct IntuiMessage *msg;
        Wait(1UL << np.window->UserPort->mp_SigBit);
        while ((msg = GT_GetIMsg(np.window->UserPort)) != NULL)
        {
            ULONG cls = msg->Class;
            UWORD code = msg->Code;
            struct Gadget *g = (struct Gadget *)msg->IAddress;
            UWORD id = (g != NULL) ? g->GadgetID : 0;
            GT_ReplyIMsg(msg);

            if (cls == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cls == IDCMP_REFRESHWINDOW)
            {
                GT_BeginRefresh(np.window);
                GT_EndRefresh(np.window, TRUE);
                GT_RefreshWindow(np.window, NULL);
                draw_layout();
            }
            else if (cls == IDCMP_INTUITICKS)
            {
                /* IntuiTicks arrive roughly ten times a second.  A five-second
                   poll keeps external Online/Offline commands visible without
                   continually opening the status interface. */
                if (++ticks >= 50)
                {
                    ticks = 0;
                    update_live_state();
                }
            }
            else if (cls == IDCMP_GADGETUP)
            {
                const char *name = string_value(np.g_name);
                switch (id)
                {
                    case GID_INTERFACE:
                        load_form((LONG)code);
                        break;
                    case GID_PANEL:
                        show_panel((ULONG)code);
                        break;
                    case GID_NEW:
                        set_attr(np.g_interface, GTLV_Selected, (ULONG)~0UL);
                        clear_form();
                        break;
                    case GID_IPV4:
                        set_static_fields((BOOL)(code == AMI_IPTYPE_STATIC));
                        break;
                    case GID_IPV6:
                        set_static6_fields((BOOL)(code == AMI_IP6TYPE_STATIC));
                        break;
                    case GID_DEVICE_BROWSE:
                        draw_device_browse_icon();
                        browse_device();
                        draw_device_browse_icon();
                        break;
                    case GID_SAVE:
                        if (np.active_panel == NP_PANEL_UPDATES)
                            (VOID)save_updates(TRUE);
                        else
                            (VOID)save_form(FALSE);
                        break;
                    case GID_APPLY:
                        if (np.active_panel != NP_PANEL_UPDATES)
                            (VOID)save_form(TRUE);
                        break;
                    case GID_UPD_CHANNEL: np_upd_channel = code; break;
                    case GID_UPD_USE: (VOID)save_updates(FALSE); break;
                    case GID_UPD_CHECK: check_now(); break;
                    case GID_LIVE_ACTION:
                        update_live_state();
                        if (np.live_state == NP_LIVE_OFFLINE &&
                            run_command("Online", name, FALSE) == 0)
                            set_status("Interface is online.");
                        else if (np.live_state == NP_LIVE_ONLINE &&
                                 run_command("Offline", name, FALSE) == 0)
                            set_status("Interface is offline.");
                        else if (np.live_state == NP_LIVE_OFFLINE ||
                                 np.live_state == NP_LIVE_ONLINE)
                            requester("State change failed.");
                        break;
                    case GID_REMOVE: remove_form(); break;
                    case GID_CLOSE: done = TRUE; break;
                    default: break;
                }
                update_live_state();
            }
        }
    }
}

/*
 * Intuition, GadTools and System() run on the caller's stack, and a Shell
 * gives a command 4,096 bytes: the stack-frame gate sees the editor's own
 * calls but not an EasyRequest or a GadTools refresh on top of them, silently,
 * without an MMU.  The icon asks for 8 KB; a Shell does not.  Eight KB is
 * already sufficient; below that the editor runs
 * on its own 16 KB stack -- the same trampoline fetch uses (fetch.c).
 * netprefs_trampoline() has no locals and no arguments and stays noinline:
 * between the two StackSwap() calls a stack local of its own would read the
 * wrong memory.
 */
#define NETPREFS_STACK_SIZE (16UL * 1024UL)
#define NETPREFS_SAFE_STACK (8UL * 1024UL)

static struct StackSwapStruct np_sss;
static int                    np_result;

static int netprefs_run(void);

static __attribute__((noinline)) VOID netprefs_trampoline(VOID)
{
    StackSwap(&np_sss);
    np_result = netprefs_run();
    StackSwap(&np_sss);
}

int main(int argc, char **argv)
{
    struct Task *me = FindTask(NULL);
    ULONG        have = (ULONG)me->tc_SPUpper - (ULONG)me->tc_SPLower;
    APTR         stack;

    (VOID)argc;
    (VOID)argv;

    if (have >= NETPREFS_SAFE_STACK)
        return netprefs_run();

    stack = AllocMem(NETPREFS_STACK_SIZE, MEMF_ANY);
    if (stack == NULL)
    {
        tool_error("not enough memory for NetPrefs' 16 KB working stack");
        return RETURN_FAIL;
    }

    np_sss.stk_Lower   = stack;
    np_sss.stk_Upper   = (ULONG)stack + NETPREFS_STACK_SIZE;
    np_sss.stk_Pointer = (APTR)((ULONG)stack + NETPREFS_STACK_SIZE);
    netprefs_trampoline();
    FreeMem(stack, NETPREFS_STACK_SIZE);
    return np_result;
}

static int netprefs_run(void)
{
    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 37);
    GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 37);
    GadToolsBase = OpenLibrary("gadtools.library", 37);
    if (IntuitionBase == NULL || GfxBase == NULL || GadToolsBase == NULL)
    {
        if (GadToolsBase != NULL) CloseLibrary(GadToolsBase);
        if (GfxBase != NULL) CloseLibrary((struct Library *)GfxBase);
        if (IntuitionBase != NULL) CloseLibrary((struct Library *)IntuitionBase);
        return RETURN_FAIL;
    }

    scan_interfaces();
    load_updates();
    np_active_auto = np_upd_auto;
    np_active_channel = np_upd_channel;
    if (!make_window())
    {
        requester("Cannot open window: needs a 640x200 Workbench screen and "
                  "OS 2.04.");
        close_ui();
        CloseLibrary(GadToolsBase);
        CloseLibrary((struct Library *)GfxBase);
        CloseLibrary((struct Library *)IntuitionBase);
        return RETURN_FAIL;
    }
    if (np.count != 0)
    {
        set_attr(np.g_interface, GTLV_Selected, 0);
        load_form(0);
    }
    else clear_form();
    update_live_state();
    draw_layout();
    event_loop();
    close_ui();
    CloseLibrary(GadToolsBase);
    CloseLibrary((struct Library *)GfxBase);
    CloseLibrary((struct Library *)IntuitionBase);
    return RETURN_OK;
}
