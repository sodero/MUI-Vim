/*
 * VIM - Vi IMproved    by Bram Moolenaar
 *
 * *****************************************************************
 * *****************************************************************
 * *****************************************************************
 * *****************************************************************
 * *              This is not a part of the official               *
 * *              version of Vim found on www.vim.org              *
 * *****************************************************************
 * *****************************************************************
 * *****************************************************************
 * *****************************************************************
 *
 * MUI support by Ola S�der. AmigaOS4 port by KAS1E.
 *
 * Do ":help uganda"  in Vim to read copying and usage conditions.
 * Do ":help credits" in Vim to see a list of people who contributed.
 * See README.txt for an overview of the Vim source code.
 */

#include "vim.h"
#include "version.h"

#include <libraries/asl.h>
#include <mui/TheBar_mcc.h>
#include <graphics/rpattr.h>
#include <proto/muimaster.h>
#include <proto/icon.h>
#include <proto/iffparse.h>
#include <devices/input.h>
#if __has_include(<devices/rawkeycodes.h>)
# include <devices/rawkeycodes.h>
#else
# include <libraries/keymap.h>
# ifndef RAWKEY_DELETE
#  define RAWKEY_DELETE     0x46
# endif
# ifndef RAWKEY_INSERT
#  define RAWKEY_INSERT     0x47
# endif
# ifndef RAWKEY_PAGEUP
#  define RAWKEY_PAGEUP     0x48
# endif
# ifndef RAWKEY_PAGEDOWN
#  define RAWKEY_PAGEDOWN   0x49
# endif
# ifndef RAWKEY_F11
#  define RAWKEY_F11        0x4B
# endif
# define RAWKEY_UP          0x4C
# define RAWKEY_DOWN        0x4D
# define RAWKEY_RIGHT       0x4E
# define RAWKEY_LEFT        0x4F
# ifndef RAWKEY_F1
#  define RAWKEY_F1         0x50
#  define RAWKEY_F2         0x51
#  define RAWKEY_F3         0x52
#  define RAWKEY_F4         0x53
#  define RAWKEY_F5         0x54
#  define RAWKEY_F6         0x55
#  define RAWKEY_F7         0x56
#  define RAWKEY_F8         0x57
#  define RAWKEY_F9         0x58
#  define RAWKEY_F10        0x59
# endif
# ifndef RAWKEY_HELP
#  define RAWKEY_HELP       0x5F
# endif
# ifndef RAWKEY_F12
#  define RAWKEY_F12        0x6F
# endif
# ifndef RAWKEY_HOME
#  define RAWKEY_HOME       0x70
# endif
# ifndef RAWKEY_END
#  define RAWKEY_END        0x71
# endif
# define RAWKEY_NM_WHEEL_UP     0x7A
# define RAWKEY_NM_WHEEL_DOWN   0x7B
# define RAWKEY_NM_WHEEL_LEFT   0x7C
# define RAWKEY_NM_WHEEL_RIGHT  0x7D
#endif
#include <clib/alib_protos.h>
#include <libraries/gadtools.h>
#include <proto/graphics.h>
#include <proto/cybergraphics.h>
#include <proto/keymap.h>
#ifdef __amigaos4__
# include <proto/utility.h>
# include <dos/obsolete.h>
#else
# include <cybergraphx/cybergraphics.h>
# include <clib/utility_protos.h>
#endif

#if defined(__amigaos4__) || defined(__amigaos3__)
typedef unsigned long IPTR;
struct Library *MUIMasterBase = NULL;
struct MUIMasterIFace *IMUIMaster = NULL;
struct Library *CyberGfxBase = NULL;
struct CyberGfxIFace *ICyberGfx = NULL;
#endif

//------------------------------------------------------------------------------
// Macros - MUI
//------------------------------------------------------------------------------
#ifdef __MORPHOS__
# define DISPATCH_GATE(C) &C ## Gate
# define DISPATCH_ARGS void
# define DISPATCH_HEAD \
  Class *cls = (Class *) REG_A0; \
  Object *obj = (Object *) REG_A2; \
  Msg msg = (Msg) REG_A1
# define CLASS_DEF(C) \
  static IPTR C ## Dispatch (void); \
  static struct MUI_CustomClass * C ## Class; \
  const struct EmulLibEntry C ## Gate = \
  { TRAP_LIB, 0, (void (*) (void)) C ## Dispatch }; \
  struct C ## Data
#else
# define DISPATCH_HEAD
# ifdef __amigaos3__
// BOOPSI calls dispatchers with arguments in registers on 68k.
#  define DISPATCH_ARGS Class *cls __asm("a0"), Object *obj __asm("a2"), \
  Msg msg __asm("a1")
# else
#  define DISPATCH_ARGS Class *cls, Object *obj, Msg msg
# endif
# define DISPATCH_GATE(C) C ## Dispatch
# define CLASS_DEF(C) \
  struct MUI_CustomClass * C ## Class; \
  struct C ## Data
#endif
#ifdef __AROS__
# define DISPATCH(C) BOOPSI_DISPATCHER(IPTR, C ## Dispatch, cls, obj, msg)
# define DISPATCH_END BOOPSI_DISPATCHER_END
#else
# define DISPATCH(C) static IPTR C ## Dispatch (DISPATCH_ARGS)
# define DISPATCH_END
#endif

//------------------------------------------------------------------------------
// MUI Class method definition
//------------------------------------------------------------------------------
#define METHOD(C, F, ...) struct MUIP_ ## C ## _ ## F { STACKED IPTR MethodID, \
__VA_ARGS__;}; enum { MUIM_ ## C ## _ ## F = TAG_USER + __LINE__ }; \
static IPTR C ## F(Object *me UNUSED, struct MUIP_ ## C ## _ ## F *msg, \
struct C ## Data *my UNUSED)
#define METHOD0(C, F, ...) enum { MUIM_ ## C ## _ ## F = TAG_USER + __LINE__ };\
static IPTR C ## F(Object *me UNUSED, struct C ## Data *my UNUSED)

//------------------------------------------------------------------------------
// MUI Class method dispatch
//------------------------------------------------------------------------------
#define M_FN(C, F) C ## F(obj, (struct MUIP_ ## C ## _ ## F *) msg, \
(struct C ## Data *) INST_DATA(cls,obj))
#define M_FN0(C, F) C ## F(obj, (struct C ## Data *) INST_DATA(cls,obj))
//------------------------------------------------------------------------------
// MUI Class method ID
//------------------------------------------------------------------------------
#define M_ID(C, F) MUIM_ ## C ## _ ## F

//------------------------------------------------------------------------------
//------------------------------------------------------------------------------
static Object *App, *Win, *Con, *Mnu, *Tlb, *Lsg, *Bsg, *Rsg, *Tbg, *Tbm;
static UWORD *BlankPointer;
static void gui_mui_menu_change(int begin);
static void gui_mui_findrepl_do(int type);

//------------------------------------------------------------------------------
// The tab pages line, a Register with an empty page for each tab page in Tbg.
// MUI 3.8 and Zune only take the titles when the Register is created, so it's
// created again when they change.
//------------------------------------------------------------------------------
static struct
{
    Object *reg;    // Register
    char **titles;  // NULL terminated titles of reg, NULL for the first one
    int first;      // Index of the tab page in the first page of reg
    int count;      // Number of pages in reg, 0 for the first one
#ifdef __amigaos3__
    int shown;      // Is Tbg shown?  MUI 3.8 always gives TRUE for MUIA_ShowMe
#endif
} Tab;
static Object *gui_mui_tabline_reg(char **titles, int count, int active);
static void gui_mui_tabline_free(char **titles);

//------------------------------------------------------------------------------
// The popup menus.  Vim has one for each mode, "PopUpn" for Normal mode,
// "PopUpi" for Insert mode and so on.  Each gets a Menustrip of its own, which
// VimConContextMenuBuild gives MUI when the right mouse button is pressed over
// the text area.  Pop is the text area's MUIA_ContextMenu while 'mousemodel'
// is "popup" or "popup_setpos", only to tell MUI to ask for one.
//------------------------------------------------------------------------------
static struct
{
    vimmenu_T *menu;    // A "PopUp" root menu, NULL if the slot is free
    Object *strip;      // Menustrip with the Menu of menu
} Popups[MENU_MODES];
static Object *Pop;
static Object *gui_mui_popup_strip(void);
static void gui_mui_popup_enable(void);

//------------------------------------------------------------------------------
// gui_mui_in_popup - TRUE if menu is a popup menu or in one
//------------------------------------------------------------------------------
static int gui_mui_in_popup(vimmenu_T *menu)
{
    while(menu->parent)
    {
        menu = menu->parent;
    }

    return menu_is_popup(menu->name);
}

//------------------------------------------------------------------------------
// AmigaOS 3 has no RGB rastport pens and cannot rely on cybergraphics.library
// (native AGA), so render using pens obtained from the screen colormap.
//------------------------------------------------------------------------------
#ifdef __amigaos3__
# define MUIVIM_FEAT_PENS
# define MUIVIM_PENS_MAX 128
#endif

//------------------------------------------------------------------------------
// VimCon - MUI custom class handling everything that the console normally
//          takes care of when running Vim in text mode.
//------------------------------------------------------------------------------
CLASS_DEF(VimCon)
{
    int cursor[3];
    int block, state, blink, xdelta, ydelta, xd1, yd1, xd2, yd2, width,
        height, left, right, top, bottom, fresh, xgrew, ygrew, findrepl,
        tabsel, tabmenu, tabmenunr, down, hover;
    IPTR drawflags;
    struct BitMap *bm;
    struct RastPort rp;
    struct MUI_EventHandlerNode event;
    struct MUI_InputHandlerNode ticker;
    struct MUI_InputHandlerNode timeout;
#ifdef MUIVIM_FEAT_PENS
    struct ColorMap *cm;
    int pens;
    struct { ULONG rgb; LONG pen; } pen[MUIVIM_PENS_MAX];
#endif
};
#define MUIV_VimCon_State_Idle       (1 << 0)
#define MUIV_VimCon_State_Yield      (1 << 1)
#define MUIV_VimCon_State_Timeout    (1 << 2)
#define MUIV_VimCon_State_Reset      (1 << 3)
#define MUIV_VimCon_State_Unknown    (0)
//------------------------------------------------------------------------------

#ifdef MUIVIM_FEAT_PENS
//------------------------------------------------------------------------------
// VimConPen - Get screen pen for RGB color
// Input:      RGB - 0x00RRGGBB
// Return:     Pen number
//------------------------------------------------------------------------------
static LONG VimConPen(struct VimConData *my, ULONG rgb)
{
    for(int i = 0; i < my->pens; i++)
    {
        if(my->pen[i].rgb == rgb)
        {
            return my->pen[i].pen;
        }
    }

    if(!my->cm)
    {
        return 1;
    }

    ULONG r = ((rgb >> 16) & 0xff) * 0x01010101,
          g = ((rgb >> 8) & 0xff) * 0x01010101,
          b = (rgb & 0xff) * 0x01010101;

    // Out of cache slots, use the closest pen without allocating.
    if(my->pens == MUIVIM_PENS_MAX)
    {
        return FindColor(my->cm, r, g, b, -1);
    }

    LONG pen = ObtainBestPen(my->cm, r, g, b, OBP_Precision, PRECISION_IMAGE,
        TAG_DONE);

    if(pen < 0)
    {
        return FindColor(my->cm, r, g, b, -1);
    }

    my->pen[my->pens].rgb = rgb;
    my->pen[my->pens].pen = pen;
    my->pens++;
    return pen;
}

//------------------------------------------------------------------------------
// VimConReleasePens - Release all pens obtained by VimConPen
//------------------------------------------------------------------------------
static void VimConReleasePens(struct VimConData *my)
{
    if(my->cm)
    {
        for(int i = 0; i < my->pens; i++)
        {
            ReleasePen(my->cm, my->pen[i].pen);
        }
    }

    my->pens = 0;
    my->cm = NULL;
}

//------------------------------------------------------------------------------
// VimConFill - Fill rectangle in off screen buffer with RGB color
//------------------------------------------------------------------------------
static void VimConFill(struct VimConData *my, int x, int y, int w, int h,
    ULONG rgb)
{
    if(w < 1 || h < 1)
    {
        return;
    }

    // Preserve text pen and mode, Vim sets them before drawing text.
    ULONG apen = GetAPen(&my->rp), drmd = GetDrMd(&my->rp);
    SetDrMd(&my->rp, JAM2);
    SetAPen(&my->rp, VimConPen(my, rgb));
    RectFill(&my->rp, x, y, x + w - 1, y + h - 1);
    SetAPen(&my->rp, apen);
    SetDrMd(&my->rp, drmd);
}

//------------------------------------------------------------------------------
// VimConInvert - Invert rectangle in off screen buffer
//------------------------------------------------------------------------------
static void VimConInvert(struct VimConData *my, int x, int y, int w, int h)
{
    if(w < 1 || h < 1)
    {
        return;
    }

    ULONG drmd = GetDrMd(&my->rp);
    SetDrMd(&my->rp, COMPLEMENT);
    RectFill(&my->rp, x, y, x + w - 1, y + h - 1);
    SetDrMd(&my->rp, drmd);
}

//------------------------------------------------------------------------------
// VimConMove - Move rectangle within off screen buffer
//------------------------------------------------------------------------------
static void VimConMove(struct VimConData *my, int xs, int ys, int xd, int yd,
    int w, int h)
{
    if(w < 1 || h < 1)
    {
        return;
    }

    BltBitMap(my->bm, xs, ys, my->bm, xd, yd, w, h, 0xc0, 0xff, NULL);
}
#else
# define VimConFill(M, X, Y, W, H, C) \
    FillPixelArray(&(M)->rp, X, Y, W, H, C)
# define VimConInvert(M, X, Y, W, H) \
    InvertPixelArray(&(M)->rp, X, Y, W, H)
# define VimConMove(M, XS, YS, XD, YD, W, H) \
    MovePixelArray(XS, YS, &(M)->rp, XD, YD, W, H)
#endif

//------------------------------------------------------------------------------
// VimConAppMessage - AppMessage notification handler
// Input:             Message
// Return:            0
//------------------------------------------------------------------------------
METHOD(VimCon, AppMessage, Message)
{
    // We assume that all arguments are valid files that we have the permission
    // to read from, the number of files equals the number of arguments.
    struct AppMessage *m = (struct AppMessage *) msg->Message;
    char_u **fnames = calloc(m->am_NumArgs, sizeof(char_u *));

    if(!fnames)
    {
        emsg(_(e_out_of_memory));
        return 0;
    }

    BPTR owd = CurrentDir(m->am_ArgList->wa_Lock);
    int arg = 0, nfiles = 0;

    // Save the names of everything we have the permission to read from, files
    // and drawers.  Vim decides what to do with them.
    while(arg < m->am_NumArgs)
    {
        CurrentDir(m->am_ArgList[arg].wa_Lock);

        // If we can get a read lock, Vim might be able to use this.
        BPTR f = Lock((STRPTR) m->am_ArgList[arg++].wa_Name, ACCESS_READ);

        if(!f)
        {
            continue;
        }

        // Allocate buffer for current filename.
        char_u *fn = calloc(PATH_MAX, sizeof(char_u));

        if(!fn)
        {
            UnLock(f);

            while(nfiles--)
            {
                // Free all entries.
                free(fnames[nfiles]);
            }

            emsg(_(e_out_of_memory));
            break;
        }

        if(NameFromLock(f, (STRPTR) fn, PATH_MAX))
        {
            fnames[nfiles++] = fn;
        }
        else
        {
            free(fn);
        }

        UnLock(f);
    }

    // Don't do anything if all we get is garbage.
    if(nfiles <= 0)
    {
        // Nothing to pass over to Vim.
        free(fnames);

        CurrentDir(owd);
        return 0;
    }

    // Transpose and cap mouse coordinates.
    int x = m->am_MouseX - my->left;
    int y = m->am_MouseY - my->top;

    x = x > 0 ? x : 0;
    y = y > 0 ? y : 0;
    x = x >= my->width ? my->width - 1 : x;
    y = y >= my->height ? my->height - 1 : y;

    // There was something among the arguments that we could not acquire a read
    // lock for. Shrink list before handing it over to Vim.
    if(nfiles < m->am_NumArgs)
    {
        char_u **shrunk = calloc(nfiles, sizeof(char_u *));

        // Keep the old list if this fails, Vim only looks at nfiles of them.
        if(shrunk)
        {
            // Copy old contents to new list.
            for(arg = 0; arg < nfiles; ++arg)
            {
                shrunk[arg] = fnames[arg];
            }

            // Replace old list with new list.
            free(fnames);
            fnames = shrunk;
        }
    }

    // Vim will sometimes try to interact with the user when handling drops.
    // Activate window to save one annoying mouse click.
    set(Win, MUIA_Window_Activate, TRUE);
    gui_handle_drop(x, y, 0, fnames, nfiles);

    // Go back to where we started and show whatever was read.
    CurrentDir(owd);
    return 0;
}

//------------------------------------------------------------------------------
// VimConStopBlink - Disable cursor blinking
// Input:            -
// Return:           TRUE on state change, FALSE otherwise
//------------------------------------------------------------------------------
METHOD0(VimCon, StopBlink)
{
    if(!my->blink || my->block)
    {
        return FALSE;
    }

    // Remove input handler and reset status.  Without a bitmap we're not set
    // up, cleanup removed the handler.
    if(my->bm)
    {
        DoMethod(_app(me), MUIM_Application_RemInputHandler, &my->ticker);
    }

    my->blink = 0;
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConIsBlinking - Get cursor state
// Input:             -
// Return:            TRUE if cursor is blinking, FALSE otherwise
//------------------------------------------------------------------------------
METHOD0(VimCon, IsBlinking)
{
    // Indexing any of the delays?
    return my->blink ? TRUE : FALSE;
}

//------------------------------------------------------------------------------
// VimConIsBlinkOff - Is the cursor blinking and in its hidden phase?  The
//                    ticker hides the cursor when blink is 1 and shows it
//                    when blink is 2.
// Input:             -
// Return:            TRUE if the cursor is hidden by blinking, FALSE otherwise
//------------------------------------------------------------------------------
METHOD0(VimCon, IsBlinkOff)
{
    return my->blink == 2 ? TRUE : FALSE;
}

//------------------------------------------------------------------------------
// VimConAboutMUI - Show MUI about window
// Input:         -
// Return:        0
//------------------------------------------------------------------------------
METHOD0(VimCon, AboutMUI)
{
    // Needed to not mess up the message loop.
    my->state |= MUIV_VimCon_State_Yield;
    DoMethod(_app(me), MUIM_Application_AboutMUI, _win(me));
    return 0;
}

//------------------------------------------------------------------------------
// VimConClear - Clear console
// Input:        -
// Return:       TRUE
//------------------------------------------------------------------------------
METHOD0(VimCon, Clear)
{
    if(!my->bm || !my->width || !my->height)
    {
        return FALSE;
    }

    VimConFill(my, 0, 0, my->width, my->height, gui.back_pixel);
    MUI_Redraw(me, MADF_DRAWOBJECT);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConMUISettings - Open MUI settings
// Input:            -
// Return:           0
//------------------------------------------------------------------------------
METHOD0(VimCon, MUISettings)
{
    // Needed to not mess up the message loop.
    my->state |= MUIV_VimCon_State_Yield;
    DoMethod(_app(me), MUIM_Application_OpenConfigWindow, _win(me));
    return 0;
}

//------------------------------------------------------------------------------
// VimConStartBlink - Enable cursor blinking
// Input:             -
// Return:            TRUE on state change, FALSE otherwise
//------------------------------------------------------------------------------
METHOD0(VimCon, StartBlink)
{
    // Nothing to do if not set up, inactive, enabled or any of the delays
    // (wait, on, off) are 0.
    if(my->block || !my->bm || !gui.in_focus || my->blink ||
        !my->cursor[0] || !my->cursor[1] || !my->cursor[2])
    {
        return FALSE;
    }

    // Not enabled and none of the delays (wait, on, off) are 0. Add input
    // handler and increase status / delay index.
    my->ticker.ihn_Millis = my->cursor[my->blink++];
    DoMethod(_app(me), MUIM_Application_AddInputHandler, &my->ticker);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConSetBlinking - Set wait, on and off values
// Input:              Wait - initial delay in ms until blinking starts
//                     On - number of ms when the cursor is shown
//                     Off - number of ms when the cursor is hidden
// Return:             TRUE
//------------------------------------------------------------------------------
METHOD(VimCon, SetBlinking, Wait, On, Off)
{
    // Accept anything. Filter later.
    my->cursor[0] = (int) msg->Wait;
    my->cursor[1] = (int) msg->Off;
    my->cursor[2] = (int) msg->On;
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConBrowse - Open file requester
// Input:         Title - Title of the file requester to be created
//                Drawer - Initial drawer, NULL for the current one
//                File - Initial file name, NULL for none
//                Pattern - AmigaDOS pattern of the files to show, NULL to
//                          show all files and no pattern gadget
//                Save - TRUE to select a file to write to
//                Dirs - TRUE to select a drawer instead of a file
// Return:        Path of the selected file, or absolute path of the selected
//                drawer / NULL if cancelled
//------------------------------------------------------------------------------
METHOD(VimCon, Browse, Title, Drawer, File, Pattern, Save, Dirs)
{
    STRPTR res = NULL;
    struct FileRequester *req;

    // Create file requester.
    req = MUI_AllocAslRequestTags(ASL_FileRequest,
        (IPTR) ASLFR_TitleText, msg->Title,
        (IPTR) ASLFR_InitialDrawer, msg->Drawer ? msg->Drawer : (IPTR) "",
        (IPTR) ASLFR_InitialFile, msg->File ? msg->File : (IPTR) "",
        (IPTR) (msg->Pattern ? ASLFR_InitialPattern : TAG_IGNORE), msg->Pattern,
        (IPTR) ASLFR_DoPatterns, (IPTR) (msg->Pattern ? TRUE : FALSE),
        (IPTR) ASLFR_DoSaveMode, msg->Save,
        (IPTR) ASLFR_DrawersOnly, msg->Dirs,
        TAG_DONE);

    if(!req)
    {
        emsg(_(e_out_of_memory));
        return (IPTR) NULL;
    }

    // Go to sleep and show requester.
    set(App, MUIA_Application_Sleep, TRUE);

    BOOL ok = MUI_AslRequestTags(req, TAG_DONE);

    if(ok && msg->Dirs)
    {
        // An empty drawer is the current one, give Vim the full path.
        res = (STRPTR) FullName_save((char_u *) req->fr_Drawer, FALSE);
    }
    else if(ok && *req->fr_File)
    {
        // 2 extra bytes for term 0 + AddPart() separator
        size_t s = STRLEN(req->fr_Drawer) + STRLEN(req->fr_File) + 2;

        // Vim will take care of freeing this memory.
        res = calloc(s, sizeof(unsigned char));

        if(res)
        {
            // Prepare the result
            STRCPY(res, req->fr_Drawer);
            AddPart(res, req->fr_File, s);
        }
    }

    // Free memory and wake up.
    set(App, MUIA_Application_Sleep, FALSE);
    MUI_FreeAslRequest(req);
    return (IPTR) res;
}

//------------------------------------------------------------------------------
// VimConDialog - Open a modal dialog with a message and buttons
// Input:         Title - Title of the dialog window, NULL for the default
//                Message - Text to show, lines separated by '\n'
//                Buttons - Button labels separated by DLG_BUTTON_SEP, the
//                          character after DLG_HOTKEY_CHAR is the hotkey
//                Default - Number (from 1) of the button that <CR> presses,
//                          0 for none
//                Text - Buffer of IOSIZE bytes with the initial contents of
//                       a text field, which is updated with the edited text,
//                       NULL for no text field
// Return:        Number (from 1) of the button pressed, 0 if the dialog was
//                cancelled, -1 on failure
//------------------------------------------------------------------------------
// Return ID of the close request, button n returns this + n.
#define MUIV_VimCon_Dialog_ID MAKE_ID('V','D','L','G')
METHOD(VimCon, Dialog, Title, Message, Buttons, Default, Text)
{
    // The labels are made in place, they are never longer than the input.
    char_u *buf = vim_strsave((char_u *) msg->Buttons);

    if(!buf)
    {
        return (IPTR) -1;
    }

    // The buttons go in a row, unless 'guioptions' has 'v'.
    Object *grp = MUI_NewObject(MUIC_Group,
        (IPTR) MUIA_Group_Horiz,
            (IPTR) (vim_strchr(p_go, GO_VERTICAL) == NULL),
        TAG_END);

    if(!grp)
    {
        vim_free(buf);
        return (IPTR) -1;
    }

    Object *act = NULL;
    IPTR cnt = 0;

    for(char_u *p = buf; p;)
    {
        char_u *lbl = p, *d = p;
        int key = NUL;

        while(*p != NUL && *p != DLG_BUTTON_SEP)
        {
            // Drop a single DLG_HOTKEY_CHAR and use the character after it as
            // the hotkey, a double one is a literal DLG_HOTKEY_CHAR.
            if(*p == DLG_HOTKEY_CHAR && *++p != DLG_HOTKEY_CHAR)
            {
                if(key == NUL && *p != NUL && *p != DLG_BUTTON_SEP &&
                    (*mb_ptr2len)(p) == 1)
                {
                    key = *p;
                }

                continue;
            }

            int len = (*mb_ptr2len)(p);
            mch_memmove(d, p, len);
            d += len;
            p += len;
        }

        // Find the next label before terminating this one, d can be at the
        // separator.
        p = *p == DLG_BUTTON_SEP ? p + 1 : NULL;
        *d = NUL;

        // The same as the KeyButton() macro, hotkeys work without a qualifier.
        Object *btn = MUI_NewObject(MUIC_Text,
            (IPTR) MUIA_Frame, (IPTR) MUIV_Frame_Button,
            (IPTR) MUIA_Background, (IPTR) MUII_ButtonBack,
            (IPTR) MUIA_Font, (IPTR) MUIV_Font_Button,
            (IPTR) MUIA_InputMode, (IPTR) MUIV_InputMode_RelVerify,
            (IPTR) MUIA_CycleChain, (IPTR) TRUE,
            (IPTR) MUIA_Text_PreParse, (IPTR) "\33c",
            (IPTR) MUIA_Text_Contents, (IPTR) lbl,
            (IPTR) MUIA_Text_HiChar, (IPTR) key,
            (IPTR) MUIA_ControlChar, (IPTR) TOLOWER_LOC(key),
            TAG_END);

        if(!btn)
        {
            MUI_DisposeObject(grp);
            vim_free(buf);
            return (IPTR) -1;
        }

        DoMethod(grp, OM_ADDMEMBER, btn);
        DoMethod(btn, MUIM_Notify, (IPTR) MUIA_Pressed, (IPTR) FALSE,
            (IPTR) App, (IPTR) 2, (IPTR) MUIM_Application_ReturnID,
            (IPTR) (MUIV_VimCon_Dialog_ID + ++cnt));

        if(cnt == msg->Default)
        {
            act = btn;
        }
    }

    // The text objects have their own copies of the labels.
    vim_free(buf);

    Object *str = NULL;

    if(msg->Text)
    {
        str = MUI_NewObject(MUIC_String,
            (IPTR) MUIA_Frame, (IPTR) MUIV_Frame_String,
            (IPTR) MUIA_CycleChain, (IPTR) TRUE,
            (IPTR) MUIA_String_MaxLen, (IPTR) IOSIZE,
            (IPTR) MUIA_String_Contents, (IPTR) msg->Text,
            TAG_END);

        if(!str)
        {
            MUI_DisposeObject(grp);
            return (IPTR) -1;
        }

        // <CR> in the text field presses the default button.
        if(act)
        {
            DoMethod(str, MUIM_Notify, (IPTR) MUIA_String_Acknowledge,
                (IPTR) MUIV_EveryTime, (IPTR) App, (IPTR) 2,
                (IPTR) MUIM_Application_ReturnID,
                (IPTR) (MUIV_VimCon_Dialog_ID + msg->Default));
        }

        // Type into the text field right away.
        act = str;
    }

    // If this fails, MUI disposes of the objects created so far, grp and str
    // too.
    Object *dlg = MUI_NewObject(MUIC_Window,
        (IPTR) MUIA_Window_Title,
            (IPTR) (msg->Title ? msg->Title : (IPTR) _("Vim dialog")),
        (IPTR) MUIA_Window_RefWindow, (IPTR) Win,
        (IPTR) MUIA_Window_LeftEdge, (IPTR) MUIV_Window_LeftEdge_Centered,
        (IPTR) MUIA_Window_TopEdge, (IPTR) MUIV_Window_TopEdge_Centered,
        (IPTR) MUIA_Window_RootObject, (IPTR) MUI_NewObject(MUIC_Group,
            (IPTR) MUIA_Group_Child, (IPTR) MUI_NewObject(MUIC_Text,
                (IPTR) MUIA_Frame, (IPTR) MUIV_Frame_Text,
                (IPTR) MUIA_Background, (IPTR) MUII_TextBack,
                (IPTR) MUIA_Text_Contents, (IPTR) msg->Message,
                TAG_END),
            (IPTR) (str ? MUIA_Group_Child : TAG_IGNORE), (IPTR) str,
            (IPTR) MUIA_Group_Child, (IPTR) grp,
            TAG_END),
        TAG_END);

    if(!dlg)
    {
        return (IPTR) -1;
    }

    // <Esc> and the close gadget cancel the dialog.
    DoMethod(dlg, MUIM_Notify, (IPTR) MUIA_Window_CloseRequest, (IPTR) TRUE,
        (IPTR) App, (IPTR) 2, (IPTR) MUIM_Application_ReturnID,
        (IPTR) MUIV_VimCon_Dialog_ID);

    // Windows don't open while the application is iconified, and Vim waits
    // for the answer.
    set(App, MUIA_Application_Iconified, FALSE);
    DoMethod(App, OM_ADDMEMBER, dlg);

    // Put the Vim window, not the application, to sleep while the dialog is
    // open.
    set(Win, MUIA_Window_Sleep, TRUE);
    set(dlg, MUIA_Window_Open, TRUE);

    IPTR res = (IPTR) -1, opened = FALSE, sig = 0;
    BOOL quit = FALSE, brk = FALSE;
    get(dlg, MUIA_Window_Open, &opened);

    if(opened)
    {
        if(act)
        {
            set(dlg, MUIA_Window_ActiveObject, act);
        }

        // Run the message loop until the dialog is answered.  A quit request
        // or a break signal cancels the dialog, and is passed on afterwards
        // to the main loop in gui_mch_wait_for_chars().
        while(res == (IPTR) -1)
        {
            IPTR id = DoMethod(App, MUIM_Application_NewInput, &sig);

            if(id >= MUIV_VimCon_Dialog_ID && id <= MUIV_VimCon_Dialog_ID + cnt)
            {
                res = id - MUIV_VimCon_Dialog_ID;
            }
            else if(id == (IPTR) MUIV_Application_ReturnID_Quit)
            {
                quit = TRUE;
                res = 0;
            }
            else if(sig)
            {
                sig = Wait(sig | SIGBREAKF_CTRL_C);

                if(sig & SIGBREAKF_CTRL_C)
                {
                    brk = TRUE;
                    res = 0;
                }
            }
        }

        // Return the text even if the dialog was cancelled, as GTK does.
        if(str)
        {
            STRPTR txt = NULL;
            get(str, MUIA_String_Contents, &txt);

            if(txt)
            {
                vim_strncpy((char_u *) msg->Text, (char_u *) txt, IOSIZE - 1);
            }
        }

        set(dlg, MUIA_Window_Open, FALSE);
    }

    set(Win, MUIA_Window_Sleep, FALSE);
    DoMethod(App, OM_REMMEMBER, dlg);
    MUI_DisposeObject(dlg);

    if(opened)
    {
        // Give the keyboard back to Vim.
        set(Win, MUIA_Window_Activate, TRUE);
    }

    if(quit)
    {
        DoMethod(App, MUIM_Application_ReturnID,
            (IPTR) MUIV_Application_ReturnID_Quit);
    }

    if(brk)
    {
        SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C);
    }

    return res;
}

//------------------------------------------------------------------------------
// VimConGetScreenDim - Get the screen size as Vim wants it: Vim adds its base
//                      size to the text area and checks that against this,
//                      so give it the room the text area has on the screen
//                      plus the base size.
// Input:               WidthPtr - int * to contain (output) width
//                      HeightPtr - int * to contain (output) height
// Return:              Area
//------------------------------------------------------------------------------
METHOD(VimCon, GetScreenDim, WidthPtr, HeightPtr)
{
    int *w = (int *) msg->WidthPtr, *h = (int *) msg->HeightPtr;

    // Not set up (iconified), the window can't change size now.  As far as
    // Vim is concerned the screen is exactly as big as the shell.
    if(!my->bm || !_window(me))
    {
        *w = gui.num_cols * gui.char_width + gui_get_base_width();
        *h = gui.num_rows * gui.char_height + gui_get_base_height();
        return (*w) * (*h);
    }

    // The screen minus everything around the text area (window frame,
    // toolbar, scrollbars).  SetShellSize keeps the window within the same
    // screen size.
    struct Window *win = _window(me);
    struct Screen *s = win->WScreen;

    *w = s->Width - (win->Width - _mwidth(me)) + gui_get_base_width();
    *h = s->Height - (win->Height - _mheight(me)) + gui_get_base_height();
    return (*w) * (*h);
}

//------------------------------------------------------------------------------
// VimConGetMouse - Get the mouse position relative to the text area
// Input:           XPtr - int * to contain (output) x
//                  YPtr - int * to contain (output) y
// Return:          TRUE if the window is open, FALSE otherwise (x and y -1)
//------------------------------------------------------------------------------
METHOD(VimCon, GetMouse, XPtr, YPtr)
{
    int *x = (int *) msg->XPtr, *y = (int *) msg->YPtr;

    // Not set up (iconified), the mouse can't be on the text area.
    if(!my->bm || !_window(me))
    {
        *x = *y = -1;
        return FALSE;
    }

    // Intuition keeps the window's mouse position up to date, relative to the
    // window, like the IDCMP messages the event handlers get.
    *x = _window(me)->MouseX - my->left;
    *y = _window(me)->MouseY - my->top;
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConSetMouse - Move the pointer.
// Input:           X - x relative to the text area
//                  Y - y relative to the text area
// Return:          TRUE if the pointer was moved, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimCon, SetMouse, X, Y)
{
    struct Window *w = _window(me);

    // Not set up (iconified), the text area isn't on the screen.
    if(!my->bm || !w)
    {
        return FALSE;
    }

    struct IEPointerPixel pp = { 0 };
    struct InputEvent ie = { 0 };

    pp.iepp_Screen = w->WScreen;
    pp.iepp_Position.X = w->LeftEdge + my->left + (LONG) msg->X;
    pp.iepp_Position.Y = w->TopEdge + my->top + (LONG) msg->Y;
    ie.ie_Class = IECLASS_NEWPOINTERPOS;
    ie.ie_SubClass = IESUBCLASS_PIXEL;
    ie.ie_Code = IECODE_NOBUTTON;
    ie.ie_EventAddress = &pp;

    IPTR res = FALSE;
    struct MsgPort *port = CreateMsgPort();

    if(port)
    {
        struct IOStdReq *io = (struct IOStdReq *)
            CreateIORequest(port, sizeof(struct IOStdReq));

        if(io)
        {
            if(!OpenDevice((STRPTR) "input.device", 0,
                           (struct IORequest *) io, 0))
            {
                io->io_Command = IND_WRITEEVENT;
                io->io_Data = &ie;
                io->io_Length = sizeof(ie);
                res = DoIO((struct IORequest *) io) ? FALSE : TRUE;
                CloseDevice((struct IORequest *) io);
            }

            DeleteIORequest((struct IORequest *) io);
        }

        DeleteMsgPort(port);
    }

    return res;
}

//------------------------------------------------------------------------------
// VimConSetShellSize - Resize the window to give the text area a new size
// Input:               Width - Text area width in pixels
//                      Height - Text area height in pixels
//                      Direction - RESIZE_HOR, RESIZE_VERT or RESIZE_BOTH
// Return:              TRUE if the window was resized, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimCon, SetShellSize, Width, Height, Direction)
{
    // Not set up (iconified), nothing to resize.
    if(!my->bm)
    {
        return FALSE;
    }

    struct Window *w = _window(me);
    struct Screen *s = w->WScreen;

    // Everything but the text area (frame, toolbar, scrollbars) stays.
    LONG ww = w->Width, wh = w->Height, x = w->LeftEdge, y = w->TopEdge;

    if(msg->Direction & RESIZE_HOR)
    {
        ww += (LONG) msg->Width - my->width;
    }

    if(msg->Direction & RESIZE_VERT)
    {
        wh += (LONG) msg->Height - my->height;
    }

    // Within the limits MUI set and the screen, move the window if it would
    // stick out.
    ww = ww > s->Width ? s->Width : ww;
    ww = ww > w->MaxWidth ? w->MaxWidth : ww;
    ww = ww < w->MinWidth ? w->MinWidth : ww;
    wh = wh > s->Height ? s->Height : wh;
    wh = wh > w->MaxHeight ? w->MaxHeight : wh;
    wh = wh < w->MinHeight ? w->MinHeight : wh;
    x = x + ww > s->Width ? s->Width - ww : x;
    y = y + wh > s->Height ? s->Height - wh : y;

    if(ww == w->Width && wh == w->Height)
    {
        return FALSE;
    }

    // Asynchronous, MUI lays out the window again when it's done and we tell
    // Vim the size the text area got (GetState).
    ChangeWindowBox(w, x < 0 ? 0 : x, y < 0 ? 0 : y, ww, wh);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConSetWinPos - Move the window
// Input:            X - Left edge
//                   Y - Top edge
// Return:           TRUE if the window was moved, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimCon, SetWinPos, X, Y)
{
    // Not set up (iconified), nothing to move.
    if(!my->bm)
    {
        return FALSE;
    }

    struct Window *w = _window(me);
    struct Screen *s = w->WScreen;
    LONG x = (LONG) msg->X, y = (LONG) msg->Y;

    // Keep all of the window on the screen.
    x = x + w->Width > s->Width ? s->Width - w->Width : x;
    y = y + w->Height > s->Height ? s->Height - w->Height : y;
    x = x < 0 ? 0 : x;
    y = y < 0 ? 0 : y;

    if(x == w->LeftEdge && y == w->TopEdge)
    {
        return FALSE;
    }

    // Relative, it doesn't undo a size change that's still pending.
    MoveWindow(w, x - w->LeftEdge, y - w->TopEdge);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConSetTitle - Set window title
// Input:           Title - Window title
// Return:          TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimCon, SetTitle, Title)
{
    if(!msg->Title)
    {
        return FALSE;
    }

    set(Win, MUIA_Window_Title, msg->Title);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConTicker - Event handler managing cursor state
// Input:         -
// Return:        TRUE if state changed, FALSE otherwise
//------------------------------------------------------------------------------
METHOD0(VimCon, Ticker)
{
    // Only on (2) or off (1) here.
    if(my->blink < 1 || my->blink > 2)
    {
        // Stop, or we'll be back on the next tick.
        DoMethod(_app(me), MUIM_Application_RemInputHandler, &my->ticker);
        my->blink = 0;
        internal_error("VimConTicker()");
        return FALSE;
    }

    // Remove current timer
    DoMethod(_app(me), MUIM_Application_RemInputHandler, &my->ticker);

    // Save current state.
    int state = my->blink;

    // Hide or show cursor depending on index
    if(my->blink == 1)
    {
        // Vim might invoke stop blink.
        my->blink = 0;

        // Hide cursor
        gui_undraw_cursor();
    }
    else
    {
        // Vim might invoke stop blink.
        my->blink = 0;

        // Show cursor
        gui_update_cursor(TRUE, FALSE);
    }

    // Restore state.
    my->blink = state;

    // Install new timer. Disallow values lower than 100ms (perf. reasons)
    my->ticker.ihn_Millis = my->cursor[my->blink] >= 100 ?
        my->cursor[my->blink] : 100;

    DoMethod(_app(me), MUIM_Application_AddInputHandler, &my->ticker);

    // Next index 1,2,1,2,1,2,1..
    my->blink = ~my->blink & 3;

    // Make the results visible
    MUI_Redraw(me, MADF_DRAWUPDATE);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConTimeout - Timeout handler
// Input:          -
// Return:         TRUE
//------------------------------------------------------------------------------
METHOD0(VimCon, Timeout)
{
    // Take note and keep on going
    my->state |= MUIV_VimCon_State_Timeout;
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConSetTimeout - Start a new timeout or stop the current one
// Input:             Timeout - Number of ms until the next timeout or 0.
//                              A value of 0 will disable timeouts.
// Return:            TRUE
//------------------------------------------------------------------------------
METHOD(VimCon, SetTimeout, Timeout)
{
    // The timer belongs to the application, not to the window, so that
    // timeouts work while the window is closed (iconified).
    if(my->timeout.ihn_Millis)
    {
        DoMethod(App, MUIM_Application_RemInputHandler, &my->timeout);
    }

    my->timeout.ihn_Millis = 0;
    my->state &= ~MUIV_VimCon_State_Timeout;

    if(!msg->Timeout)
    {
        return TRUE;
    }

    // At most 65535 ms, Vim waits again when the time isn't up.
    my->timeout.ihn_Millis = msg->Timeout > 0xffff ? 0xffff :
        (UWORD) msg->Timeout;

    DoMethod(App, MUIM_Application_AddInputHandler, &my->timeout);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConDirty - Tag rectangular part of raster port as dirty
// Input:        x1 - Left
//               y1 - Top
//               x2 - Right
//               y2 - Bottom
// Return:       -
//------------------------------------------------------------------------------
static void VimConDirty(struct VimConData *my, int x1, int y1, int x2, int y2)
{
    // Grow dirty region if it doesn't cover the new one. Check bounds.
    if(x1 < my->xd1)
    {
        if(x1 >= 0 && x1 < my->width)
        {
            my->xd1 = x1;
        }
        else
        {
            my->xd1 = 0;
        }
    }

    if(x2 > my->xd2)
    {
        if(x2 >= x1 && x2 < my->width)
        {
            my->xd2 = x2;
        }
        else
        {
            my->xd2 = my->width - 1;
        }
    }

    if(y1 < my->yd1)
    {
        if((y1 >= 0 && y1 < my->height))
        {
            my->yd1 = y1;
        }
        else
        {
            my->yd1 = 0;
        }
    }

    if(y2 > my->yd2)
    {
        if((y2 >= y1 && y2 < my->height))
        {
            my->yd2 = y2;
        }
        else
        {
            my->yd2 = my->height - 1;
        }
    }
}

//------------------------------------------------------------------------------
// VimConClean - Consider raster port clean
// Input:        -
// Return:       -
//------------------------------------------------------------------------------
static void VimConClean(struct VimConData *my)
{
    // Start with a 'negative' size
    my->xd1 = my->yd1 = INT_MAX;
    my->xd2 = my->yd2 = INT_MIN;
}

//------------------------------------------------------------------------------
// VimConDrawHollowCursor - Draw outline cursor
// Input:                   Row - Y
//                          Col - X
//                          Color - RGB color of cursor
// Return:                  TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimCon, DrawHollowCursor, Row, Col, Color)
{
    // Not set up (iconified), nothing to draw into.
    if(!my->bm)
    {
        return FALSE;
    }

    int x1 = msg->Col * my->xdelta, y1 = msg->Row * my->ydelta,
        x2 = x1 + my->xdelta - 1, y2 = y1 + my->ydelta - 1;

    if(x2 <= x1 || y2 <= y1)
    {
        return FALSE;
    }

    VimConFill(my, x1, y1, my->xdelta, 1, msg->Color);
    VimConFill(my, x1, y1, 1, my->ydelta, msg->Color);
    VimConFill(my, x1, y2, my->xdelta, 1, msg->Color);
    VimConFill(my, x2, y1, 1, my->ydelta, msg->Color);
    VimConDirty(my, x1, y1, x2, y2);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConDrawPartCursor - Draw part of cursor
// Input:                 Row - Y
//                        Col - X
//                        Width - Width in pixels
//                        Height - Height in pixels
//                        Color - RGB color
// Return:                TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimCon, DrawPartCursor, Row, Col, Width, Height, Color)
{
    // Not set up (iconified), nothing to draw into.
    if(!my->bm)
    {
        return FALSE;
    }

    // At the bottom of the cell, like other GUIs.  TxSpacing is horizontal,
    // the cell has no spacing below the text.
    int x = msg->Col * my->xdelta, xs = msg->Width,
        y = msg->Row * my->ydelta + my->ydelta - msg->Height,
        ys = msg->Height;

    if(xs < 1 || ys < 1)
    {
        return FALSE;
    }

    VimConFill(my, x, y, xs, ys, msg->Color);
    VimConDirty(my, x, y, x + xs, y + ys);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConInvertRect - Invert colors in rectangular character block
// Input:             Row - Top character row
//                    Col - Left character column
//                    Rows - Number of rows
//                    Cols - Number of columns
// Return:            TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimCon, InvertRect, Row, Col, Rows, Cols)
{
    // Not set up (iconified), nothing to draw into.
    if(!my->bm)
    {
        return FALSE;
    }

    int x = msg->Col * my->xdelta, xs = my->xdelta * msg->Cols,
        y = msg->Row * my->ydelta, ys = my->ydelta * msg->Rows;

    if(xs < 1 || ys < 1)
    {
        return FALSE;
    }

    VimConInvert(my, x, y, xs, ys);
    VimConDirty(my, x, y, x + xs, y + ys);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConFillBlock - Fill character block with color
// Input:            Row1 - Top character row
//                   Col1 - Left character column
//                   Row2 - Bottom character row
//                   Col2 - Right character column
//                   Color - RGB color
// Return:           TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimCon, FillBlock, Row1, Col1, Row2, Col2, Color)
{
    // Not set up (iconified), nothing to draw into.
    if(!my->bm)
    {
        return FALSE;
    }

    int x = msg->Col1 * my->xdelta, xs = my->xdelta * (msg->Col2 + 1) - x,
        y = msg->Row1 * my->ydelta, ys = my->ydelta * (msg->Row2 + 1) - y;

    if(xs < 1 || ys < 1)
    {
        return FALSE;
    }

    // We might be dealing with incomplete characters
    if(xs + x > my->width)
    {
        xs = my->width - x;
    }

    if(ys + y > my->height)
    {
        ys = my->height - y;
    }

    VimConFill(my, x, y, xs, ys, msg->Color);
    VimConDirty(my, x, y, x + xs, y + ys);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConDeleteLines - Delete line(s) of text / insert empty line(s) within
//                     rectangular text region
// Input:              Row - (1st) row to delete / where to insert empty line(s)
//                     Lines - Number of lines to delete / insert
//                     RegLeft - Left side of text region
//                     RegRight - Right side of text region
//                     RegBottom - Bottom of text region
//                     Color - RGB color used to fill empty lines
// Return:             TRUE if state changed, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimCon, DeleteLines, Row, Lines, RegLeft, RegRight, RegBottom, Color)
{
    // Not set up (iconified), nothing to draw into.
    if(!my->bm)
    {
        return FALSE;
    }

    int n = (int) msg->Lines;

    if(!n)
    {
        return FALSE;
    }

    int yctop, ycsiz, ydst, ysrc, xsrcdst = my->xdelta * msg->RegLeft,
        xsize = my->xdelta * (msg->RegRight + 1) - xsrcdst,
        ysize = my->ydelta * (msg->RegBottom + 1) - msg->Row * my->ydelta;

    if(n > 0)
    {
        // Deletion
        ysize -= n * my->ydelta;
        ydst = msg->Row * my->ydelta;
        ysrc = ydst + n * my->ydelta;
        yctop = ydst + ysize;
        ycsiz = n * my->ydelta;
        VimConDirty(my, xsrcdst, ydst,  xsrcdst + xsize, yctop + ycsiz);
    }
    else
    {
        // Insertion
        ysize += n * my->ydelta;
        yctop = ysrc = msg->Row * my->ydelta;
        ydst = ysrc - n * my->ydelta;
        ycsiz = - (n * my->ydelta);
        VimConDirty(my, xsrcdst, yctop,  xsrcdst + xsize, ydst + ysize);
    }

    // Blit and fill the abandoned area with color
    VimConMove(my, xsrcdst, ysrc, xsrcdst, ydst, xsize, ysize);
    VimConFill(my, xsrcdst, yctop, xsize, ycsiz, msg->Color);
    return TRUE;
}

#ifndef RPTAG_FgColor
# ifdef RPTAG_APenColor
#  define RPTAG_FgColor RPTAG_APenColor
# else
#  define RPTAG_FgColor TAG_IGNORE
# endif
#endif
#ifndef RPTAG_BgColor
# ifdef RPTAG_BPenColor
#  define RPTAG_BgColor RPTAG_BPenColor
# else
#  define RPTAG_BgColor TAG_IGNORE
# endif
#endif
#ifndef RPTAG_PenMode
# define RPTAG_PenMode TAG_IGNORE
#endif
#if defined(__amigaos4__)
# define ALPHA_MASK 0xFF000000
#else
# define ALPHA_MASK 0x00000000
#endif
//------------------------------------------------------------------------------
// VimConSetFgColor - Set foreground color
// Input:             Color - RGB color
// Return:            TRUE
//------------------------------------------------------------------------------
METHOD(VimCon, SetFgColor, Color)
{
#ifdef MUIVIM_FEAT_PENS
    SetAPen(&my->rp, VimConPen(my, msg->Color));
#else
    // Always set it, the RastPort may have changed since the last call: on
    // AROS FillPixelArray() leaves the fill color as the foreground, and
    // MUIM_Setup gives a new RastPort.
    SetRPAttrs(&my->rp, RPTAG_FgColor, msg->Color|ALPHA_MASK, TAG_DONE);
#endif
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConSetBgColor - Set background color
// Input:             Color - RGB color
// Return:            TRUE
//------------------------------------------------------------------------------
METHOD(VimCon, SetBgColor, Color)
{
#ifdef MUIVIM_FEAT_PENS
    SetBPen(&my->rp, VimConPen(my, msg->Color));
#else
    // Always set it, see VimConSetFgColor.
    SetRPAttrs(&my->rp, RPTAG_BgColor, msg->Color|ALPHA_MASK, TAG_DONE);
#endif
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConDrawString - Render string of text
// Input:             Row - Character row
//                    Col - Character column
//                    Str - String
//                    Len - Number of characters to render
//                    Flags - DRAW_UNDERL | DRAW_BOLD | DRAW_TRANSP
// Return:            TRUE if anything was rendered, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimCon, DrawString, Row, Col, Str, Len, Flags)
{
    // Not set up (iconified), nothing to draw into.
    if(!my->bm)
    {
        return FALSE;
    }

    // Style and draw mode only change with the flags.
    if(my->drawflags != msg->Flags)
    {
        my->drawflags = msg->Flags;

        IPTR style = FS_NORMAL;

        // Translate Vim bold flag.
        if(msg->Flags & DRAW_BOLD)
        {
            style |= FSF_BOLD;
        }

        // Translate Vim underline flag.
        if(msg->Flags & DRAW_UNDERL)
        {
            style |= FSF_UNDERLINED;
        }

        IPTR mode = JAM2;

        // Translate Vim transparency flag.
        if(msg->Flags & DRAW_TRANSP)
        {
            mode = JAM1;
        }

#ifdef RPTAG_SoftStyle
        SetRPAttrs(&my->rp, RPTAG_DrMd, mode, RPTAG_SoftStyle, style, TAG_END);
#else
        SetSoftStyle(&my->rp, style, FS_NORMAL|FSF_BOLD|FSF_UNDERLINED);
        SetRPAttrs(&my->rp, RPTAG_DrMd, mode, TAG_END);
#endif
    }

    int y = msg->Row * my->ydelta, x = msg->Col * my->xdelta;

    // Tag area as dirty and move into position.
    VimConDirty(my, x, y, x + msg->Len * my->xdelta, y + my->ydelta);
    Move(&my->rp, x, y + my->rp.TxBaseline);
    Text(&my->rp, (CONST_STRPTR) msg->Str, msg->Len);

    return TRUE;
}

//------------------------------------------------------------------------------
// VimConNew - Overloading OM_NEW
// Input:      See BOOPSI docs
// Return:     See BOOPSI docs
//------------------------------------------------------------------------------
static IPTR VimConNew(Class *cls, Object *obj, struct opSet *msg)
{
    struct TagItem tags[] =
    {
        { .ti_Tag = MUIA_Frame, .ti_Data = MUIV_Frame_None },
        { .ti_Tag = MUIA_InputMode, .ti_Data = MUIV_InputMode_None },
        { .ti_Tag = MUIA_FillArea, .ti_Data = TRUE },
        { .ti_Tag = MUIA_Font, .ti_Data =  MUIV_Font_Fixed },
        { .ti_Tag = TAG_MORE, .ti_Data = (IPTR) msg->ops_AttrList }
    };

    obj = (Object *) DoSuperMethod(cls, obj, OM_NEW, tags, NULL);

    // Creating the application fails, gui_mch_init() reports it.
    if(!obj)
    {
        return (IPTR) NULL;
    }

    struct VimConData *my = INST_DATA(cls,obj);
    my->bm = NULL;
    my->cursor[0] = 700;
    my->cursor[1] = 250;
    my->cursor[2] = 400;
    my->xdelta = my->ydelta = 1;
    my->xd1 = my->yd1 = INT_MAX;
    my->xd2 = my->yd2 = INT_MIN;
    my->xgrew = my->ygrew = INT_MAX;
    my->state = MUIV_VimCon_State_Idle;
    my->block = FALSE;
    my->blink = my->width =
    my->height = my->left = my->right =
    my->top = my->bottom = my->fresh = my->findrepl = 0;
    my->tabsel = my->tabmenu = my->tabmenunr = 0;
    my->down = -1;
    my->hover = FALSE;
#ifdef MUIVIM_FEAT_PENS
    my->cm = NULL;
    my->pens = 0;
#endif
    my->timeout.ihn_Object = obj;
    my->timeout.ihn_Millis = 0;
    my->timeout.ihn_Flags = MUIIHNF_TIMER;
    my->timeout.ihn_Method = M_ID(VimCon, Timeout);
    my->ticker.ihn_Object = obj;
    my->ticker.ihn_Flags = MUIIHNF_TIMER;
    my->ticker.ihn_Method = M_ID(VimCon, Ticker);
    my->event.ehn_Priority = 1;
    my->event.ehn_Flags = 0;
    my->event.ehn_Object = obj;
    my->event.ehn_Class = NULL;
    my->event.ehn_Events = IDCMP_RAWKEY |
#ifdef __amigaos4__
        IDCMP_EXTENDEDMOUSE |
#endif
        IDCMP_MOUSEBUTTONS;
    return (IPTR) obj;
}

//------------------------------------------------------------------------------
// VimConSetupBitmap - Allocate and initialize bitmap related settings.
// Input:              -
// Return:             TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
static IPTR VimConSetupBitmap(Class *cls, Object *obj)
{
    // The screen the window opens on, which isn't necessarily the default
    // public screen.  The pens are from there too.
    struct Screen *scr = _screen(obj);
    struct VimConData *my = INST_DATA(cls,obj);

    my->bm = (struct BitMap *) AllocBitMap
        (GetBitMapAttr(scr->RastPort.BitMap, BMA_WIDTH),
        GetBitMapAttr(scr->RastPort.BitMap, BMA_HEIGHT),
        GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH),
#ifndef __MORPHOS__
        BMF_CLEAR,
        scr->RastPort.BitMap
#else
        BMF_CLEAR | BMF_REQUESTVMEM,
        NULL
#endif
        );

    // The window doesn't open, gui_mch_init() reports it.
    if(!my->bm)
    {
        return FALSE;
    }

    // The new buffer is empty, Vim must repaint all of it.
    my->fresh = TRUE;

    // Initial RP settings
    InitRastPort(&my->rp);
    my->rp.BitMap = my->bm;
    SetRPAttrs(&my->rp, RPTAG_DrMd, JAM2,
        RPTAG_PenMode, FALSE,
        RPTAG_FgColor, 0, RPTAG_BgColor, 0, TAG_DONE);
    SetFont(&my->rp, _font(obj));

    // Matches no flags, so the next VimConDrawString sets style and draw mode
    // in the new RastPort.
    my->drawflags = ~(IPTR) 0;

    // Make room for smearing, no overlap allowed
    my->rp.TxSpacing = my->rp.Font->tf_BoldSmear;

    // If we aren't using a bitmap font we need to do more work to determine the
    // right amount of spacing necessary to avoid overlap
    if(!(my->rp.Font->tf_Flags & FPF_DESIGNED))
    {
        struct TextExtent te;
        TextExtent(&my->rp, (STRPTR) "VI", 2, &te);
        int xs = te.te_Extent.MaxX - te.te_Extent.MinX;
        xs -= my->rp.TxWidth * 2;
        my->rp.TxSpacing += xs;
    }

    my->xdelta = my->rp.TxWidth + my->rp.TxSpacing;
    my->ydelta = my->rp.TxHeight;
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConSetup - Overloading MUIM_Setup
// Input:        See MUI docs
// Return:       See MUI docs
//------------------------------------------------------------------------------
static IPTR VimConSetup(Class *cls, Object *obj, struct MUI_RenderInfo *msg)
{
    // Setup parent class, if this fails the window doesn't open and
    // gui_mch_init() reports it.
    if(!DoSuperMethodA(cls, obj, (Msg) msg))
    {
        return FALSE;
    }

    struct VimConData *my = INST_DATA(cls,obj);

#ifdef MUIVIM_FEAT_PENS
    my->cm = _screen(obj)->ViewPort.ColorMap;
#endif

    if(!VimConSetupBitmap(cls, obj))
    {
        return FALSE;
    }

    // Set Vim globals.
    gui.char_width = my->xdelta;
    gui.char_height = my->ydelta;
    gui.scrollbar_width = gui.scrollbar_height = 0;
    gui.toolbar_height = 0;
    gui.menu_height = 0;

    // Install the main event handler
    DoMethod(_win(obj), MUIM_Window_AddEventHandler, &my->event);

    // Clear Vim blocker
    my->block = FALSE;

    // Install blink handler if previously present
    if(my->blink)
    {
        DoMethod(_app(obj), MUIM_Application_AddInputHandler, &my->ticker);
    }

    return TRUE;
}

//------------------------------------------------------------------------------
// VimConCleanup - Overloading MUIM_Cleanup
// Input:          See MUI docs
// Return:         See MUI docs
//------------------------------------------------------------------------------
static IPTR VimConCleanup(Class *cls, Object *obj, Msg msg)
{
    struct VimConData *my = INST_DATA(cls,obj);

    // Remove cursor blink timer if present
    if(my->blink)
    {
        DoMethod(_app(obj), MUIM_Application_RemInputHandler, &my->ticker);
    }

    // Input handler for keys and mouse is always present
    DoMethod(_win(obj), MUIM_Window_RemEventHandler, &my->event);

    // The window takes the blank pointer with it.
    gui.pointer_hidden = false;

    // Free off screen buffer
    if(my->bm)
    {
        FreeBitMap(my->bm);
        my->bm = NULL;
    }

#ifdef MUIVIM_FEAT_PENS
    VimConReleasePens(my);
#endif

    // Let the superclass do its part
    return (IPTR) DoSuperMethodA(cls, obj, (Msg) msg);
}

//------------------------------------------------------------------------------
// VimConAddEvent - Add event subscription to event handler
// Input:           IDCMP event to add
// Return:          -
//------------------------------------------------------------------------------
static void VimConAddEvent(Class *cls, Object *obj, IPTR event)
{
    struct VimConData *my = INST_DATA(cls,obj);

    // Don't add events more than once.
    if(event == (my->event.ehn_Events & event))
    {
        return;
    }

    // Can't modify event handlers, we need to remove and add them again.
    DoMethod(_win(obj), MUIM_Window_RemEventHandler, &my->event);
    my->event.ehn_Events |= event;
    DoMethod(_win(obj), MUIM_Window_AddEventHandler, &my->event);
}

//------------------------------------------------------------------------------
// VimConRemEvent - Remove event subscription from event handler
// Input:           IDCMP event to remove
// Return:          -
//------------------------------------------------------------------------------
static void VimConRemEvent(Class *cls, Object *obj, ULONG event)
{
    struct VimConData *my = INST_DATA(cls,obj);

    // Don't remove what's not there.
    if(!(my->event.ehn_Events & event))
    {
        return;
    }

    // Can't modify event handlers, we need to remove and add them again.
    DoMethod(_win(obj), MUIM_Window_RemEventHandler, &my->event);
    my->event.ehn_Events &= ~event;
    DoMethod(_win(obj), MUIM_Window_AddEventHandler, &my->event);
}

//------------------------------------------------------------------------------
// VimConMoves - Get pointer moves without a button down while Vim wants them
//               (see VimConHover) or the pointer is hidden, else stop getting
//               them.  IDCMP_MOUSEMOVE is a message for every move.
// Input:        -
// Return:       -
//------------------------------------------------------------------------------
static void VimConMoves(Class *cls, Object *obj)
{
    struct VimConData *my = INST_DATA(cls,obj);
    int want = my->hover || gui.pointer_hidden;

    // Dragging, the button release sets this up.
    if(my->down >= 0)
    {
        return;
    }

    // Not set up (iconified), Setup adds the handler with these events.
    if(!my->bm)
    {
        my->event.ehn_Events = want ?
            my->event.ehn_Events | IDCMP_MOUSEMOVE :
            my->event.ehn_Events & ~IDCMP_MOUSEMOVE;
        return;
    }

    if(want)
    {
        VimConAddEvent(cls, obj, IDCMP_MOUSEMOVE);
    }
    else
    {
        VimConRemEvent(cls, obj, IDCMP_MOUSEMOVE);
    }
}

//------------------------------------------------------------------------------
// VimConHover - Say whether Vim wants pointer moves without a button down, for
//               'mousefocus', 'mousemoveevent' and popup windows.  See
//               VimConMoves.
// Input:        Enable - TRUE if Vim wants them, FALSE otherwise
// Return:       TRUE
//------------------------------------------------------------------------------
METHOD(VimCon, Hover, Enable)
{
    my->hover = msg->Enable ? TRUE : FALSE;
    VimConMoves(VimConClass->mcc_Class, me);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConPointer - Hide or show the pointer ('mousehide').  Intuition shows a
//                 blank sprite instead.
// Input:          TRUE to hide, FALSE to show
// Return:         -
//------------------------------------------------------------------------------
static void VimConPointer(Class *cls, Object *obj, int hide)
{
    struct VimConData *my = INST_DATA(cls,obj);
    struct Window *w = my->bm ? _window(obj) : NULL;

    if((hide ? true : false) == gui.pointer_hidden)
    {
        return;
    }

    if(hide)
    {
        // Two control words, one line of two words, two end words.  Chip
        // memory for the classic chip set.  Freed in gui_mch_exit().
        if(!BlankPointer)
        {
            BlankPointer = AllocVec(6 * sizeof(UWORD), MEMF_CLEAR |
#ifdef __amigaos3__
                MEMF_CHIP);
#else
                MEMF_ANY);
#endif
        }

        if(!w || !BlankPointer)
        {
            return;
        }

        SetPointer(w, BlankPointer, 1, 16, 0, 0);
    }
    else
    if(w)
    {
        ClearPointer(w);
    }

    gui.pointer_hidden = hide ? true : false;

    // The first pointer move shows it again.
    VimConMoves(cls, obj);
}

//------------------------------------------------------------------------------
// VimConMouseHide - Hide or show the pointer
// Input:            Hide - TRUE to hide, FALSE to show
// Return:           TRUE
//------------------------------------------------------------------------------
METHOD(VimCon, MouseHide, Hide)
{
    VimConPointer(VimConClass->mcc_Class, me, msg->Hide ? TRUE : FALSE);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConMouseModifiers - Vim mouse modifiers from IntuiMessage qualifiers
// Input:                 Qualifier
// Return:                MOUSE_SHIFT, MOUSE_CTRL and MOUSE_ALT bits
//------------------------------------------------------------------------------
static int VimConMouseModifiers(UWORD q)
{
    return ((q & (IEQUALIFIER_LSHIFT|IEQUALIFIER_RSHIFT)) ? MOUSE_SHIFT : 0) |
        ((q & IEQUALIFIER_CONTROL) ? MOUSE_CTRL : 0) |
        ((q & (IEQUALIFIER_LALT|IEQUALIFIER_RALT)) ? MOUSE_ALT : 0);
}

//------------------------------------------------------------------------------
// VimConMouseOutside - Check if the pointer is outside the text area
// Input:               Instance data, IntuiMessage
// Return:              TRUE if outside, FALSE otherwise
//------------------------------------------------------------------------------
static int VimConMouseOutside(struct VimConData *my, struct IntuiMessage *im)
{
    // right and bottom are the last pixels inside.
    return im->MouseX < my->left || im->MouseX > my->right ||
        im->MouseY < my->top || im->MouseY > my->bottom;
}

//------------------------------------------------------------------------------
// VimConMouseScrollEvent - Determine in which direction we need to scroll.
//                          Only for a pointer outside the text area.
// Input:                   IDCMP MOUSEMOVE event messaage
// Return:                  Vim mouse scroll event
//------------------------------------------------------------------------------
static int VimConMouseScrollEvent(Class *cls, Object *obj,
    struct MUIP_HandleEvent *msg)
{
    struct VimConData *my = INST_DATA(cls,obj);
    int x = msg->imsg->MouseX, y = msg->imsg->MouseY;

    // One direction at a time, the codes don't combine (MOUSE_4 | MOUSE_7 is
    // MOUSE_MOVE).
    return y < my->top ? MOUSE_4 : y > my->bottom ? MOUSE_5 :
        x < my->left ? MOUSE_7 : MOUSE_6;
}

//------------------------------------------------------------------------------
// VimConMouseMove - Handle mouse dragging
// Input:            IDCMP MOUSEMOVE or INTUITICKS
// Return:           TRUE
//------------------------------------------------------------------------------
static int VimConMouseMove(Class *cls, Object *obj,
    struct MUIP_HandleEvent *msg)
{
    struct VimConData *my = INST_DATA(cls,obj);
    static int x = 0, y = 0, tick = FALSE;

    // No button down: the pointer moved, see VimConHover.
    if(my->down < 0)
    {
        if(msg->imsg->Class != IDCMP_MOUSEMOVE ||
           VimConMouseOutside(my, msg->imsg))
        {
            return FALSE;
        }

        gui_mouse_moved(msg->imsg->MouseX - my->left,
                        msg->imsg->MouseY - my->top);

        // Only wake Vim up when it has something to do.
        return !vim_is_input_buf_empty();
    }

    // Replace MOUSEMOVE with INTUITICKS when we're outside
    if(VimConMouseOutside(my, msg->imsg))
    {
        int event = VimConMouseScrollEvent(cls, obj, msg);
        gui_send_mouse_event(event, x, y, FALSE, 0);

        // But only do it once
        if(!tick)
        {
            VimConRemEvent(cls, obj, IDCMP_MOUSEMOVE);
            VimConAddEvent(cls, obj, IDCMP_INTUITICKS);
            tick = TRUE;
        }
    }
    // Replace INTUITICKS with MOUSEMOVE when we're inside
    else
    {
        x = msg->imsg->MouseX - my->left;
        y = msg->imsg->MouseY - my->top;

        // But only do it once
        if(tick)
        {
            VimConRemEvent(cls, obj, IDCMP_INTUITICKS);
            VimConAddEvent(cls, obj, IDCMP_MOUSEMOVE);
            tick = FALSE;
        }
    }

    gui_send_mouse_event(MOUSE_DRAG, x, y, FALSE,
        VimConMouseModifiers(msg->imsg->Qualifier));
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConMouseRepeated - Check if a click comes within 'mousetime' of the
//                       previous one
// Input:                Time of this click, time of the previous one
// Return:               TRUE if it does, FALSE otherwise
//------------------------------------------------------------------------------
static int VimConMouseRepeated(ULONG s, ULONG us, ULONG s0, ULONG us0)
{
    // Long ago, or the first click: don't overflow.
    if(s < s0 || s - s0 > 60)
    {
        return FALSE;
    }

    long ms = (long) (s - s0) * 1000 + ((long) us - (long) us0) / 1000;
    return ms >= 0 && ms < p_mouset;
}

//------------------------------------------------------------------------------
// VimConMouseHandleButton - Handle mouse click and release
// Input:                    IDCMP MOUSEBUTTON event messaage
// Return:                   TRUE if handled, FALSE otherwise.
//------------------------------------------------------------------------------
static int VimConMouseHandleButton(Class *cls, Object *obj,
    struct MUIP_HandleEvent *msg)
{
    // When each button was last pressed.
    static ULONG secs[2], micros[2];

    struct VimConData *my = INST_DATA(cls,obj);
    struct IntuiMessage *im = msg->imsg;
    int button;

    // The right button is for the window's menus or the popup menu, see
    // VimConContextMenuBuild.
    switch(im->Code)
    {
        case SELECTDOWN: case SELECTUP: button = MOUSE_LEFT; break;
        case MIDDLEDOWN: case MIDDLEUP: button = MOUSE_MIDDLE; break;
        default: return FALSE;
    }

    int x = im->MouseX - my->left, y = im->MouseY - my->top,
        mods = VimConMouseModifiers(im->Qualifier);

    // Button pressed within region -> start dragging.  Even if another one is
    // down: its release may never come (let go in another window), and Vim
    // copes with a press without a release.
    if(!(im->Code & IECODE_UP_PREFIX))
    {
        if(VimConMouseOutside(my, im))
        {
            return FALSE;
        }

        // Vim counts the clicks, it only needs to know if this one comes
        // soon enough after the previous one.
        int repeated = VimConMouseRepeated(im->Seconds, im->Micros,
            secs[button], micros[button]);

        secs[button] = im->Seconds;
        micros[button] = im->Micros;
        my->down = button;
        VimConAddEvent(cls, obj, IDCMP_MOUSEMOVE);
        gui_send_mouse_event(button, x, y, repeated, mods);
        return TRUE;
    }

    // Button released -> stop dragging if we're doing so.
    if(button != my->down)
    {
        return FALSE;
    }

    // Keep the pointer moves wanted without a button, see VimConMoves.
    my->down = -1;
    VimConRemEvent(cls, obj, IDCMP_INTUITICKS);
    VimConMoves(cls, obj);

    gui_send_mouse_event(MOUSE_RELEASE, x, y, FALSE, mods);
    return TRUE;
}

//------------------------------------------------------------------------------
// Special keys: raw key code and the Vim key code it's sent as.  Also used by
// gui_mch_haskey().
//------------------------------------------------------------------------------
static struct
{
    UWORD code;
    char_u vim_code0;
    char_u vim_code1;
} special_keys[] =
{
    { RAWKEY_UP,       'k', 'u' },
    { RAWKEY_DOWN,     'k', 'd' },
    { RAWKEY_LEFT,     'k', 'l' },
    { RAWKEY_RIGHT,    'k', 'r' },
    { RAWKEY_F1,       'k', '1' },
    { RAWKEY_F2,       'k', '2' },
    { RAWKEY_F3,       'k', '3' },
    { RAWKEY_F4,       'k', '4' },
    { RAWKEY_F5,       'k', '5' },
    { RAWKEY_F6,       'k', '6' },
    { RAWKEY_F7,       'k', '7' },
    { RAWKEY_F8,       'k', '8' },
    { RAWKEY_F9,       'k', '9' },
    { RAWKEY_F10,      'k', ';' },
    { RAWKEY_F11,      'F', '1' },
    { RAWKEY_F12,      'F', '2' },
    { RAWKEY_HELP,     '%', '1' },
    { RAWKEY_DELETE,   'k', 'D' },
    { RAWKEY_INSERT,   'k', 'I' },
    { RAWKEY_HOME,     'k', 'h' },
    { RAWKEY_END,      '@', '7' },
    { RAWKEY_PAGEUP,   'k', 'P' },
    { RAWKEY_PAGEDOWN, 'k', 'N' }
};

//------------------------------------------------------------------------------
// VimConHandleRaw - Handle raw key event
// Input:            Instance data, IDCMP RAW event message
// Return:           TRUE
//------------------------------------------------------------------------------
static int VimConHandleRaw(Class *cls, Object *obj,
    struct MUIP_HandleEvent *msg)
{
    struct VimConData *my = INST_DATA(cls,obj);
    static TEXT b[4];
    static char_u s[6];
    static struct InputEvent ie = { .ie_Class = IECLASS_RAWKEY };

    ie.ie_Code = msg->imsg->Code;
    ie.ie_Qualifier = msg->imsg->Qualifier;
    ie.ie_position.ie_addr = *((APTR *) msg->imsg->IAddress);

    // Are we dealing with a vanilla key?
    WORD w = msg->imsg->Code == RAWKEY_DELETE ? 0 :
        MapRawKey(&ie, (STRPTR) b, 4, 0);

    if(w == 1)
    {
        if(p_mh)
        {
            VimConPointer(cls, obj, TRUE);
        }

        add_to_input_buf(b, w);
        return TRUE;
    }

    // No, something else....
    switch(msg->imsg->Code)
    {
        case RAWKEY_NM_WHEEL_DOWN:
            gui_send_mouse_event(MOUSE_5, msg->imsg->MouseX - my->left,
                                 msg->imsg->MouseY - my->top, FALSE,
                                 VimConMouseModifiers(msg->imsg->Qualifier));
            return TRUE;

        case RAWKEY_NM_WHEEL_UP:
            gui_send_mouse_event(MOUSE_4, msg->imsg->MouseX - my->left,
                                 msg->imsg->MouseY - my->top, FALSE,
                                 VimConMouseModifiers(msg->imsg->Qualifier));
            return TRUE;

        case RAWKEY_NM_WHEEL_LEFT:
            gui_send_mouse_event(MOUSE_7, msg->imsg->MouseX - my->left,
                                 msg->imsg->MouseY - my->top, FALSE,
                                 VimConMouseModifiers(msg->imsg->Qualifier));
            return TRUE;

        case RAWKEY_NM_WHEEL_RIGHT:
            gui_send_mouse_event(MOUSE_6, msg->imsg->MouseX - my->left,
                                 msg->imsg->MouseY - my->top, FALSE,
                                 VimConMouseModifiers(msg->imsg->Qualifier));
            return TRUE;
    }

    int c = 0;

    for(size_t i = 0; i < ARRAY_LENGTH(special_keys); i++)
    {
        if(special_keys[i].code == msg->imsg->Code)
        {
            c = TO_SPECIAL(special_keys[i].vim_code0,
                           special_keys[i].vim_code1);
            break;
        }
    }

    if(!c)
    {
        return FALSE;
    }

    int m = (msg->imsg->Qualifier & IEQUALIFIER_CONTROL) ? MOD_MASK_CTRL : 0;

    m |= (msg->imsg->Qualifier &
         (IEQUALIFIER_LALT|IEQUALIFIER_RALT)) ? MOD_MASK_ALT : 0;
    m |= (msg->imsg->Qualifier &
         (IEQUALIFIER_LSHIFT|IEQUALIFIER_RSHIFT)) ? MOD_MASK_SHIFT : 0;
    m |= (msg->imsg->Qualifier &
         (IEQUALIFIER_LCOMMAND|IEQUALIFIER_RCOMMAND)) ? MOD_MASK_META : 0;

    c = simplify_key(c, &m);

    int l = 0;

    if(m)
    {
        s[l++] = CSI;
        s[l++] = KS_MODIFIER;
        s[l++] = (char_u) m;
    }

    if(IS_SPECIAL(c))
    {
        s[l++] = CSI;
        s[l++] = K_SECOND(c);
        s[l++] = K_THIRD(c);
    }
    else
    {
        s[l++] = (char_u) c;
    }

    if(p_mh)
    {
        VimConPointer(cls, obj, TRUE);
    }

    add_to_input_buf(s, l);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConHandleEvent - Top-level IDCMP event handler
// Input:              IDCMP event
// Return:             See MUI docs
//------------------------------------------------------------------------------
static IPTR VimConHandleEvent(Class *cls, Object *obj,
    struct MUIP_HandleEvent *msg)
{
    struct VimConData *my = INST_DATA(cls,obj);
    int handled = FALSE;

    // Show a hidden pointer on any mouse move or click in the window, like
    // other GUIs.
    if(gui.pointer_hidden && (msg->imsg->Class == IDCMP_MOUSEMOVE ||
                              msg->imsg->Class == IDCMP_MOUSEBUTTONS))
    {
        VimConPointer(cls, obj, FALSE);
    }

    if(msg->imsg->Class == IDCMP_RAWKEY)
    {
        handled = VimConHandleRaw(cls, obj, msg);
    }
    else
    if(msg->imsg->Class == IDCMP_MOUSEBUTTONS)
    {
        handled = VimConMouseHandleButton(cls, obj, msg);
    }
    else
    if(msg->imsg->Class == IDCMP_MOUSEMOVE ||
       msg->imsg->Class == IDCMP_INTUITICKS)
    {
        handled = VimConMouseMove(cls, obj, msg);
    }
#ifdef __amigaos4__
    else
    if(msg->imsg->Class == IDCMP_EXTENDEDMOUSE &&
       msg->imsg->Code == IMSGCODE_INTUIWHEELDATA)
    {
        struct IntuiWheelData *iwd = (struct IntuiWheelData *)
            msg->imsg->IAddress;

        msg->imsg->Code = iwd->WheelY < 0 ? RAWKEY_NM_WHEEL_UP :
            iwd->WheelY > 0 ? RAWKEY_NM_WHEEL_DOWN :
            iwd->WheelX < 0 ? RAWKEY_NM_WHEEL_LEFT :
            iwd->WheelX > 0 ? RAWKEY_NM_WHEEL_RIGHT : 0;

        handled = VimConHandleRaw(cls, obj, msg);
    }
#endif

    if(handled)
    {
        my->state |= MUIV_VimCon_State_Yield;
        return MUI_EventHandlerRC_Eat;
    }

    // Leave unhandled events to our parent class, also when an earlier event
    // gave Vim something to do: the right mouse button shows the popup menu.
    return DoSuperMethodA(cls, obj, (Msg) msg);
}

//------------------------------------------------------------------------------
// VimConMinMax - Overloading MUIM_AskMinMax
// Input:         See MUI docs
// Return:        See MUI docs
//------------------------------------------------------------------------------
static IPTR VimConMinMax(Class *cls, Object *obj, struct MUIP_AskMinMax *msg)
{
    IPTR r = (IPTR) DoSuperMethodA(cls, obj, (Msg) msg);
    struct VimConData *my = INST_DATA(cls,obj);

    // Can't happen, MUI asks only after MUIM_Setup succeeded.
    if(!my->bm)
    {
        return r;
    }

    msg->MinMaxInfo->MaxWidth = GetBitMapAttr(my->bm, BMA_WIDTH);
    msg->MinMaxInfo->MaxHeight = GetBitMapAttr(my->bm, BMA_HEIGHT);
    msg->MinMaxInfo->MinWidth += msg->MinMaxInfo->MaxWidth >> 3L;
    msg->MinMaxInfo->MinHeight += msg->MinMaxInfo->MaxHeight >> 3L;
    LONG w = msg->MinMaxInfo->DefWidth + (LONG) Columns * my->xdelta,
         h = msg->MinMaxInfo->DefHeight + (LONG) Rows * my->ydelta;

    msg->MinMaxInfo->DefWidth = (WORD) (w < msg->MinMaxInfo->MinWidth ?
        msg->MinMaxInfo->MinWidth : w > msg->MinMaxInfo->MaxWidth ?
        msg->MinMaxInfo->MaxWidth : w);
    msg->MinMaxInfo->DefHeight = (WORD) (h < msg->MinMaxInfo->MinHeight ?
        msg->MinMaxInfo->MinHeight : h > msg->MinMaxInfo->MaxHeight ?
        msg->MinMaxInfo->MaxHeight : h);
    return r;
}

//------------------------------------------------------------------------------
// VimConDraw - Overloading MUIM_Draw
// Input:       See MUI docs
// Return:      See MUI docs
//------------------------------------------------------------------------------
static IPTR VimConDraw(Class *cls, Object *obj, struct MUIP_Draw *msg)
{
    IPTR r = (IPTR) DoSuperMethodA(cls, obj, (Msg) msg);
    struct VimConData *my = INST_DATA(cls,obj);

    // Update dirty parts.
    if(msg->flags & MADF_DRAWUPDATE)
    {
        if(my->xd1 == INT_MAX)
        {
            // No dirt.
            return r;
        }

        // We have atleast one pixel of dirt.
        ClipBlit(&my->rp, my->xd1, my->yd1, _rp(obj), my->left + my->xd1,
            my->top + my->yd1, my->xd2 - my->xd1 + 1, my->yd2 -
            my->yd1 + 1, 0xc0);

        // We're clean.
        VimConClean(my);
    }
    // Update everything.
    else
    if(msg->flags & MADF_DRAWOBJECT)
    {
        if(my->width < _mwidth(obj))
        {
            // We're wider. Clear new bitmap area before showing it.
            VimConFill(my, my->width, 0,  _mwidth(obj) - my->width,
                _mheight(obj), gui.back_pixel);
            my->xgrew = my->width < my->xgrew ? my->width : my->xgrew;
        }

        if(my->height < _mheight(obj))
        {
            // We're taller. Clear new bitmap area before showing it.
            VimConFill(my, 0, my->height, _mwidth(obj), _mheight(obj) -
                my->height, gui.back_pixel);
            my->ygrew = my->height < my->ygrew ? my->height : my->ygrew;
        }

        // Save sizes for use outside MUIM_Draw.
        my->bottom = _mbottom(obj);
        my->height = _mheight(obj);
        my->width = _mwidth(obj);
        my->right = _mright(obj);
        my->left = _mleft(obj);
        my->top = _mtop(obj);

        // Blit off screen bitmap to window rastport.
        ClipBlit(&my->rp, 0, 0, _rp(obj),  my->left, my->top, my->width,
            my->height, 0xc0);

        // We're clean.
        VimConClean(my);
    }

    return r;
}

//------------------------------------------------------------------------------
// VimConFlush - Show what Vim has drawn
// Input:        -
// Return:       TRUE if anything could be shown, FALSE otherwise
//------------------------------------------------------------------------------
METHOD0(VimCon, Flush)
{
    if(!my->bm)
    {
        return FALSE;
    }

    MUI_Redraw(me, MADF_DRAWUPDATE);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConCallback - Vim menu / button type callback method
// Input:           VimMenuPtr - Vim menuitem pointer
// Return:          TRUE on successful invocation of callback, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimCon, Callback, VimMenuPtr)
{
    vimmenu_T *mp = (vimmenu_T *) msg->VimMenuPtr;

    if(!mp || !mp->cb)
    {
        return FALSE;
    }

    // Treat menu / buttons like keyboard input
    my->state |= MUIV_VimCon_State_Yield;
    mp->cb(mp);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConYield - FIXME
// Input:        -
// Return:       TRUE
//------------------------------------------------------------------------------
METHOD0(VimCon, Yield)
{
    my->state |= MUIV_VimCon_State_Yield;
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConFindRepl - A button in the find or replace dialog was pressed, search
//                  or replace when GetState is called after the MUI message
//                  loop
// Input:           Type - FRD_FINDNEXT, FRD_R_FINDNEXT, FRD_REPLACE or
//                         FRD_REPLACEALL
// Return:          TRUE
//------------------------------------------------------------------------------
METHOD(VimCon, FindRepl, Type)
{
    my->findrepl = (int) msg->Type;
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConTabSel - A tab was clicked, go to its tab page when GetState is called
//                after the MUI message loop
// Input:         -
// Return:        TRUE
//------------------------------------------------------------------------------
METHOD0(VimCon, TabSel)
{
    IPTR page = 0;
    get(Tab.reg, MUIA_Group_ActivePage, &page);
    my->tabsel = Tab.first + (int) page + 1;
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConTabMenu - An item in the tab pages line menu was chosen, act on it
//                 when GetState is called after the MUI message loop
// Input:          Item - Menuitem, TABLINE_MENU_CLOSE, TABLINE_MENU_NEW or
//                        TABLINE_MENU_OPEN in MUIA_UserData
//                 Nr - Tab page the menu was opened on, 1 for the first one,
//                      0 for the current one
// Return:         TRUE
//------------------------------------------------------------------------------
METHOD(VimCon, TabMenu, Item, Nr)
{
    IPTR event = 0;
    get((Object *) msg->Item, MUIA_UserData, &event);
    my->tabmenu = (int) event;
    my->tabmenunr = (int) msg->Nr;
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConContextMenuBuild - Overloading MUIM_ContextMenuBuild, the right mouse
//                          button was pressed over the text area
// Input:                   See MUI docs
// Return:                  The popup menu of the current mode, NULL for none
//------------------------------------------------------------------------------
static IPTR VimConContextMenuBuild(Class *cls UNUSED, Object *obj UNUSED,
    struct MUIP_ContextMenuBuild *msg UNUSED)
{
    return (IPTR) gui_mui_popup_strip();
}

//------------------------------------------------------------------------------
// VimConContextMenuChoice - Overloading MUIM_ContextMenuChoice, an item in a
//                           popup menu was chosen
// Input:                    See MUI docs
// Return:                   TRUE if Vim got the menu, FALSE otherwise
//------------------------------------------------------------------------------
static IPTR VimConContextMenuChoice(Class *cls UNUSED, Object *obj,
    struct MUIP_ContextMenuChoice *msg)
{
    // The items have their Vim menu as user data, as in the window's menus.
    IPTR menu = 0;
    get(msg->item, MUIA_UserData, &menu);
    return DoMethod(obj, M_ID(VimCon, Callback), menu);
}

//------------------------------------------------------------------------------
// VimConGetState - Why did we wake up?
// Input:           -
// Return:          MUIV_VimCon_GetState_(Idle|Input|Timeout|Unknown)
//------------------------------------------------------------------------------
METHOD0(VimCon, GetState)
{
    // The window was shown or resized.  Let Vim know our size, it redraws
    // if the number of rows or columns changed.  A new off screen buffer is
    // empty, repaint all of it.
    if(my->state & MUIV_VimCon_State_Reset)
    {
        my->state &= ~MUIV_VimCon_State_Reset;

        // Closed again (iconified) before we got here, setup and show will
        // set Reset again.
        if(my->bm)
        {
            long rows = Rows, cols = Columns;
            gui_resize_shell(my->width, my->height);

            if(my->fresh && my->width && my->height)
            {
                my->fresh = FALSE;
                VimConFill(my, 0, 0, my->width, my->height, gui.back_pixel);
                VimConDirty(my, 0, 0, my->width - 1, my->height - 1);
                gui_redraw(0, 0, my->width, my->height);
            }
            // Vim had this size already if it asked for it (:set lines), then
            // it doesn't redraw.  Repaint what we cleared when we grew.
            else
            if(rows == Rows && cols == Columns)
            {
                if(my->xgrew < my->width)
                {
                    gui_redraw(my->xgrew, 0, my->width - my->xgrew,
                        my->height);
                }

                if(my->ygrew < my->height)
                {
                    gui_redraw(0, my->ygrew, my->width, my->height -
                        my->ygrew);
                }
            }

            my->xgrew = my->ygrew = INT_MAX;
            MUI_Redraw(me, MADF_DRAWUPDATE);
        }
    }

    // A button in the find or replace dialog was pressed.
    if(my->findrepl)
    {
        int type = my->findrepl;
        my->findrepl = 0;
        gui_mui_findrepl_do(type);
    }

    // A tab was clicked, or the tab pages line menu used.  This is input like
    // a key press, unless Vim can't change tab pages now.
    if(my->tabsel)
    {
        int nr = my->tabsel;
        my->tabsel = 0;

        if(send_tabline_event(nr))
        {
            my->state |= MUIV_VimCon_State_Yield;
        }
    }

    if(my->tabmenu)
    {
        int event = my->tabmenu;
        my->tabmenu = 0;
        send_tabline_menu_event(my->tabmenunr, event);
        my->state |= MUIV_VimCon_State_Yield;
    }

    // Can't idle and X at the same time
    if(my->state == MUIV_VimCon_State_Idle)
    {
        return MUIV_VimCon_State_Idle;
    }

    // Yields take precendence over timeouts
    if(my->state & MUIV_VimCon_State_Yield)
    {
        my->state = MUIV_VimCon_State_Idle;
        return MUIV_VimCon_State_Yield;
    }

    // Timeout takes precedence over nothing
    if(my->state & MUIV_VimCon_State_Timeout)
    {
        my->state = MUIV_VimCon_State_Idle;
        return MUIV_VimCon_State_Timeout;
    }

    internal_error("VimConGetState()");
    return MUIV_VimCon_State_Unknown;
}

//------------------------------------------------------------------------------
// VimConShow - Overloading MUIM_Show
// Input:       See MUI docs
// Return:      See MUI docs
//------------------------------------------------------------------------------
static IPTR VimConShow(Class *cls, Object *obj, Msg msg)
{
    // Let Vim know the console size.
    struct VimConData *my = INST_DATA(cls,obj);
    my->state |= MUIV_VimCon_State_Reset;

    return DoSuperMethodA(cls, obj, msg);
}

//------------------------------------------------------------------------------
// VimConBeep - System beep, on our screen while the window is open
// Input:       -
// Return:      TRUE
//------------------------------------------------------------------------------
METHOD0(VimCon, Beep)
{
    DisplayBeep(my->bm ? _screen(me) : NULL);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConCopy - Copy data from Vim clipboard to clipboard.device
// Input:       Clipboard
// Return:      0
//------------------------------------------------------------------------------
METHOD(VimCon, Copy, Clipboard)
{
    Clipboard_T *cbd = (Clipboard_T *) msg->Clipboard;

    if(!cbd->owned)
    {
        return 0;
    }

    clip_get_selection(cbd);
    cbd->owned = FALSE;

    long_u size;
    char_u *data;
    int type = clip_convert_selection(&data, &size, cbd);

    if(type == -1)
    {
        // Do nothing if conversion fails
        vim_free(data);
        return 0;
    }

    struct IFFHandle *iffh = AllocIFF();

    if(!iffh)
    {
        emsg(_(e_out_of_memory));
        vim_free(data);
        return 0;
    }

    iffh->iff_Stream = (IPTR) OpenClipboard(PRIMARY_CLIP);

    if(iffh->iff_Stream)
    {
        LONG ftxt = MAKE_ID('F','T','X','T'),
             chrs = MAKE_ID('C','H','R','S');

        InitIFFasClip(iffh);

        if(!OpenIFF(iffh, IFFF_WRITE))
        {
            if(!PushChunk(iffh, ftxt, ID_FORM, IFFSIZE_UNKNOWN))
            {
                if(!PushChunk(iffh, 0, chrs, IFFSIZE_UNKNOWN))
                {
                    WriteChunkBytes(iffh, data, size);
                    PopChunk(iffh);
                }

                PopChunk(iffh);
            }

            CloseIFF(iffh);
        }

        CloseClipboard((struct ClipboardHandle *) iffh->iff_Stream);
    }

    FreeIFF(iffh);
    vim_free(data);
    return 0;
}

//------------------------------------------------------------------------------
// VimConIconState - Listener for iconification events
// Input:            Iconified - Application state
// Return:           Input pass through
//------------------------------------------------------------------------------
METHOD(VimCon, IconState, Iconified)
{
    my->block = msg->Iconified;
    return msg->Iconified;
}

//------------------------------------------------------------------------------
// VimConFocus - Listener for window activation
// Input:        Active - TRUE if the window was activated, FALSE otherwise
// Return:       TRUE
//------------------------------------------------------------------------------
METHOD(VimCon, Focus, Active)
{
    // No blinking in an inactive window, like the other GUIs.  Stop before
    // gui_focus_change() draws the (hollow) cursor, Vim starts blinking again
    // when it waits for input in an active window.
    if(!msg->Active)
    {
        DoMethod(me, M_ID(VimCon, StopBlink));
        VimConPointer(VimConClass->mcc_Class, me, FALSE);
    }

    // Sets gui.in_focus, redraws the cursor and queues FocusGained or
    // FocusLost for Vim.
    gui_focus_change(msg->Active ? TRUE : FALSE);
    my->state |= MUIV_VimCon_State_Yield;
    return TRUE;
}

//------------------------------------------------------------------------------
// VimConPaste - Paste data from clipboard.device
// Input:        Clipboard
// Return:       0
//------------------------------------------------------------------------------
METHOD(VimCon, Paste, Clipboard)
{
    Clipboard_T *cbd = (Clipboard_T *) msg->Clipboard;
    struct IFFHandle *iffh = AllocIFF();

    if(!iffh)
    {
        emsg(_(e_out_of_memory));
        return 0;
    }

    iffh->iff_Stream = (IPTR) OpenClipboard(PRIMARY_CLIP);

    if(!iffh->iff_Stream)
    {
        FreeIFF(iffh);
        return 0;
    }

    LONG ftxt = MAKE_ID('F','T','X','T'), chrs = MAKE_ID('C','H','R','S'),
         cset = MAKE_ID('C','S','E','T');

    InitIFFasClip(iffh);

    // Open and set stop points
    if(!OpenIFF(iffh,IFFF_READ) && !StopChunk(iffh, ftxt, chrs) &&
        !StopChunk(iffh, ftxt, cset))
    {
        LONG stat;

        for(stat = IFFERR_EOC; stat == IFFERR_EOC; )
        {
            for(stat = ParseIFF(iffh, IFFPARSE_SCAN); !stat;
                stat = ParseIFF(iffh, IFFPARSE_SCAN))
            {
                struct ContextNode *c = CurrentChunk(iffh);

                if(!c || c->cn_Type != ftxt || c->cn_ID != chrs)
                {
                    continue;
                }

                // Start with a 1k buffer
                LONG size = 1 << 10;
                char_u *data = calloc(size, sizeof(char_u));

                if(!data)
                {
                    emsg(_(e_out_of_memory));
                    break;
                }

                LONG read = ReadChunkBytes(iffh, data, size);

                // If 1k isn't enough, ROL size until it is
                while(read == size)
                {
                    char_u *next = calloc(size << 1, sizeof(char_u));

                    if(!next)
                    {
                        emsg(_(e_out_of_memory));
                        stat = IFFERR_NOMEM;
                        break;
                    }

                    // Read some more and do some stitching
                    read += ReadChunkBytes(iffh, next + size, size);
                    memcpy(next, data, size);
                    free(data);
                    data = next;
                    size <<= 1;
                }

                // Yank unless we ran out of memory
                if(!stat)
                {
                    clip_yank_selection(MCHAR, data, read, cbd);
                }

                free(data);
            }
        }

        CloseIFF(iffh);
    }

    CloseClipboard((struct ClipboardHandle *) iffh->iff_Stream);
    FreeIFF(iffh);
    return 0;
}


//------------------------------------------------------------------------------
// VimConDispatch - MUI custom class dispatcher
// Input:           See dispatched method
// Return:          See dispatched method
//------------------------------------------------------------------------------
DISPATCH(VimCon)
{
    DISPATCH_HEAD;
    switch(msg->MethodID)
    {
        //----------------------------------------------------------------------
        // BOOPSI
        //----------------------------------------------------------------------
        case OM_NEW: return VimConNew(cls, obj, (struct opSet *) msg);
        //----------------------------------------------------------------------
        // MUI
        //----------------------------------------------------------------------
        case MUIM_AskMinMax:
            return VimConMinMax(cls, obj, (struct MUIP_AskMinMax *) msg);
        case MUIM_Cleanup: return VimConCleanup(cls, obj, msg);
        case MUIM_ContextMenuBuild: return VimConContextMenuBuild(cls, obj,
            (struct MUIP_ContextMenuBuild *) msg);
        case MUIM_ContextMenuChoice: return VimConContextMenuChoice(cls, obj,
            (struct MUIP_ContextMenuChoice *) msg);
        case MUIM_Draw: return VimConDraw(cls, obj, (struct MUIP_Draw *) msg);
        case MUIM_HandleEvent:
            return VimConHandleEvent(cls, obj, (struct MUIP_HandleEvent *) msg);
        case MUIM_Setup:
            return VimConSetup(cls, obj, (struct MUI_RenderInfo *) msg);
        case MUIM_Show: return VimConShow(cls, obj, msg);
        //----------------------------------------------------------------------
        // Custom
        //----------------------------------------------------------------------
        case M_ID(VimCon, AboutMUI): return M_FN0(VimCon, AboutMUI);
        case M_ID(VimCon, AppMessage): return M_FN(VimCon, AppMessage);
        case M_ID(VimCon, Beep): return M_FN0(VimCon, Beep);
        case M_ID(VimCon, Browse): return M_FN(VimCon, Browse);
        case M_ID(VimCon, Callback): return M_FN(VimCon, Callback);
        case M_ID(VimCon, Copy): return M_FN(VimCon, Copy);
        case M_ID(VimCon, Clear): return M_FN0(VimCon, Clear);
        case M_ID(VimCon, DeleteLines): return M_FN(VimCon, DeleteLines);
        case M_ID(VimCon, Dialog): return M_FN(VimCon, Dialog);
        case M_ID(VimCon, DrawHollowCursor):
            return M_FN(VimCon, DrawHollowCursor);
        case M_ID(VimCon, DrawPartCursor): return M_FN(VimCon, DrawPartCursor);
        case M_ID(VimCon, DrawString): return M_FN(VimCon, DrawString);
        case M_ID(VimCon, FillBlock): return M_FN(VimCon, FillBlock);
        case M_ID(VimCon, Flush): return M_FN0(VimCon, Flush);
        case M_ID(VimCon, FindRepl): return M_FN(VimCon, FindRepl);
        case M_ID(VimCon, Focus): return M_FN(VimCon, Focus);
        case M_ID(VimCon, GetScreenDim): return M_FN(VimCon, GetScreenDim);
        case M_ID(VimCon, GetMouse): return M_FN(VimCon, GetMouse);
        case M_ID(VimCon, Hover): return M_FN(VimCon, Hover);
        case M_ID(VimCon, MouseHide): return M_FN(VimCon, MouseHide);
        case M_ID(VimCon, SetMouse): return M_FN(VimCon, SetMouse);
        case M_ID(VimCon, SetShellSize): return M_FN(VimCon, SetShellSize);
        case M_ID(VimCon, SetWinPos): return M_FN(VimCon, SetWinPos);
        case M_ID(VimCon, Yield): return M_FN0(VimCon, Yield);
        case M_ID(VimCon, GetState): return M_FN0(VimCon, GetState);
        case M_ID(VimCon, IconState): return M_FN(VimCon, IconState);
        case M_ID(VimCon, InvertRect): return M_FN(VimCon, InvertRect);
        case M_ID(VimCon, IsBlinking): return M_FN0(VimCon, IsBlinking);
        case M_ID(VimCon, IsBlinkOff): return M_FN0(VimCon, IsBlinkOff);
        case M_ID(VimCon, MUISettings): return M_FN0(VimCon, MUISettings);
        case M_ID(VimCon, Paste): return M_FN(VimCon, Paste);
        case M_ID(VimCon, SetFgColor): return M_FN(VimCon, SetFgColor);
        case M_ID(VimCon, SetBgColor): return M_FN(VimCon, SetBgColor);
        case M_ID(VimCon, SetBlinking): return M_FN(VimCon, SetBlinking);
        case M_ID(VimCon, SetTimeout): return M_FN(VimCon, SetTimeout);
        case M_ID(VimCon, SetTitle): return M_FN(VimCon, SetTitle);
        case M_ID(VimCon, StartBlink): return M_FN0(VimCon, StartBlink);
        case M_ID(VimCon, StopBlink): return M_FN0(VimCon, StopBlink);
        case M_ID(VimCon, TabMenu): return M_FN(VimCon, TabMenu);
        case M_ID(VimCon, TabSel): return M_FN0(VimCon, TabSel);
        case M_ID(VimCon, Ticker): return M_FN0(VimCon, Ticker);
        case M_ID(VimCon, Timeout): return M_FN0(VimCon, Timeout);
        //----------------------------------------------------------------------
        // Fallthrough
        //----------------------------------------------------------------------
        default: return DoSuperMethodA(cls, obj, msg);
    }
}
DISPATCH_END

//------------------------------------------------------------------------------
// VimToolbar - MUI custom class handling the toolbar. Currently this class is
//              rather primitve, pretty much everything is hardcoded and slow,
//              but it does the job for now.
//------------------------------------------------------------------------------
CLASS_DEF(VimToolbar)
{
    struct MUIS_TheBar_Button *btn;
};

//------------------------------------------------------------------------------
// VimToolbarAddButton - Add button to toolbar
// Input:                ID - Vim menu item pointer
//                       Icon - Vim's built-in icon index of the item
// Return:               TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimToolbar, AddButton, ID, Icon)
{
    struct MUIS_TheBar_Button *b = my->btn;

    // Traverse our static toolbar and set up a notification if we find a match.
    while(b->img != (IPTR) MUIV_TheBar_End)
    {
        if(b->help && b->ID == msg->Icon)
        {
#ifdef __AROS__
            // Use MUIM_TheBar_GetObject + standard MUIM_Notify instead of
            // MUIM_TheBar_Notify. TheBar.mcc stores follow params as ULONG
            // which truncates 64-bit pointers on AROS x86_64.
            Object *btn = (Object *) DoMethod(me, MUIM_TheBar_GetObject,
                (IPTR) b->ID);

            if(btn)
            {
                DoMethod(btn, MUIM_Notify, (IPTR) MUIA_Pressed,
                    (IPTR) FALSE, (IPTR) Con, (IPTR) 2,
                    (IPTR) M_ID(VimCon, Callback), (IPTR) msg->ID);
            }
#else
            DoMethod(me, MUIM_TheBar_Notify, (IPTR) b->ID, (IPTR) MUIA_Pressed,
                (IPTR) FALSE, (IPTR) Con, (IPTR) 2,
                (IPTR) M_ID(VimCon, Callback), (IPTR) msg->ID);
#endif
            // Save the Vim menu item pointer as the parent class of the button.
            // Used to translate from menu item to MUI button ID.
            b->_class = (struct IClass *) msg->ID;
            return TRUE;
        }

        b++;
    }

    // No button for this item.
    return FALSE;
}

//------------------------------------------------------------------------------
// VimToolbarDisableButton - Disable button
// Input:                    ID - Vim menu item pointer
//                           Grey - TRUE to disable item, FALSE to enable
// Return:                   TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimToolbar, DisableButton, ID, Grey)
{
    struct MUIS_TheBar_Button *b = my->btn;

    // Traverse our static toolbar and look for a Vim menu item match. If we
    // find one, we can translate this into a MUI ID and use the TheBar method.
    while(b->img != MUIV_TheBar_End)
    {
        if(msg->ID == (IPTR) b->_class)
        {
            // ID found. Use TheBar method to disable / enable the button.
            DoMethod(me, MUIM_TheBar_SetAttr, (IPTR) b->ID,
                (IPTR) MUIV_TheBar_Attr_Disabled, (IPTR) msg->Grey);
            return TRUE;
        }

        b++;
    }

    // This is expected since we ignore some of the menu items.
    return FALSE;
}

//------------------------------------------------------------------------------
// VimMessage - Show message
// Input:       char *title - Window title
//              char *msg   - Message
//              char *fmt   - Gadget format
// Return:      -
//------------------------------------------------------------------------------
static void VimMessage(const char *title, const char *msg, const char *fmt)
{
#ifdef __amigaos4__
    struct TagItem tags[] = {{ .ti_Tag = ESA_Position,
        .ti_Data = REQPOS_CENTERSCREEN },
        { .ti_Tag = TAG_DONE }};
#endif
    struct EasyStruct req =
    {
        .es_StructSize   = sizeof(struct EasyStruct),
        .es_Flags        = 0,
        .es_Title        = (UBYTE *) title,
        .es_TextFormat   = (UBYTE *) msg,
        .es_GadgetFormat = (UBYTE *) fmt,
#ifdef __amigaos4__
        .es_Screen       = ((struct IntuitionBase *)
            IntuitionBase)->ActiveScreen,
        .es_TagList      = tags
#endif
    };

    EasyRequest(NULL, &req, NULL, NULL);
}

//------------------------------------------------------------------------------
// VimToolbarNew - Overloading OM_NEW
// Input:          See BOOPSI docs
// Return:         See BOOPSI docs
//------------------------------------------------------------------------------
static IPTR VimToolbarNew(Class *cls, Object *obj, struct opSet *msg)
{
    // The IDs are Vim's built-in icon indexes (toolbar_names[] in menu.c),
    // AddButton matches the menu item's iconidx against them.
    static struct MUIS_TheBar_Button b[] =
    {
        { .ID = 1, .img = 0, .help = "Open"        },
        { .ID = 2, .img = 1, .help = "Save"        },
        { .ID = 11, .img = 2, .help = "SaveAll"    },
        { .img = MUIV_TheBar_BarSpacer             },
        { .ID = 3, .img = 3, .help = "Undo"        },
        { .ID = 4, .img = 4, .help = "Redo"        },
        { .img = MUIV_TheBar_BarSpacer             },
        { .ID = 5, .img = 5, .help = "Cut"         },
        { .ID = 6, .img = 6, .help = "Copy"        },
        { .ID = 7, .img = 7, .help = "Paste"       },
        { .img = MUIV_TheBar_BarSpacer             },
        { .ID = 16, .img = 8, .help = "Replace"    },
        { .ID = 23, .img = 9,  .help = "FindNext"  },
        { .ID = 22, .img = 10, .help = "FindPrev"  },
        { .img = MUIV_TheBar_BarSpacer             },
        { .ID = 14, .img = 11, .help = "LoadSesn"  },
        { .ID = 12, .img = 12, .help = "SaveSesn"  },
        { .ID = 15, .img = 13, .help = "RunScript" },
        { .img = MUIV_TheBar_BarSpacer             },
        { .ID = 25, .img = 14, .help = "Make"      },
        { .ID = 27, .img = 15, .help = "RunCtags"  },
        { .ID = 26, .img = 16, .help = "TagJump"   },
        { .img = MUIV_TheBar_BarSpacer             },
        { .ID = 9, .img = 17, .help = "Help"       },
        { .ID = 24, .img = 18, .help = "FindHelp"  },
        { .img = MUIV_TheBar_End                   },
    };

    // User settings are ignored to achieve something which looks like the
    // toolbar on other platforms, refer to gui_mch_init() for details.
    struct TagItem tags[] =
    {
        { .ti_Tag = MUIA_Group_Horiz, .ti_Data = TRUE },
        { .ti_Tag = MUIA_TheBar_Buttons, .ti_Data = (IPTR) b },
        { .ti_Tag = MUIA_TheBar_IgnoreAppearance, .ti_Data = TRUE },
        { .ti_Tag = MUIA_TheBar_Borderless, .ti_Data = TRUE },
        { .ti_Tag = MUIA_TheBar_ViewMode, .ti_Data = MUIV_TheBar_ViewMode_Gfx },
        { .ti_Tag = MUIA_TheBar_PicsDrawer, .ti_Data = (IPTR) "VIM:icons" },
        { .ti_Tag = MUIA_TheBar_Strip, .ti_Data = (IPTR) "tb_strip.png" },
        { .ti_Tag = MUIA_TheBar_DisStrip, .ti_Data = (IPTR)"tb_dis_strip.png" },
        { .ti_Tag = MUIA_TheBar_SelStrip, .ti_Data = (IPTR)"tb_sel_strip.png" },
        { .ti_Tag = MUIA_TheBar_StripCols, .ti_Data = 19 },
        { .ti_Tag = MUIA_TheBar_StripRows, .ti_Data = TRUE },
        { .ti_Tag = MUIA_TheBar_StripHSpace, .ti_Data = FALSE },
        { .ti_Tag = MUIA_TheBar_StripVSpace, .ti_Data = FALSE },
        { .ti_Tag = TAG_MORE, .ti_Data = (IPTR) msg->ops_AttrList}
    };

    obj = (Object *) DoSuperMethod(cls, obj, OM_NEW, tags, NULL);

    if(obj)
    {
        struct VimToolbarData *my = INST_DATA(cls,obj);
        my->btn = b;
    }

    return (IPTR) obj;
}

//------------------------------------------------------------------------------
// VimToolbarDispatch - MUI custom class dispatcher
// Input:               See dispatched method
// Return:              See dispatched method
//------------------------------------------------------------------------------
DISPATCH(VimToolbar)
{
    DISPATCH_HEAD;
    switch(msg->MethodID)
    {
        //----------------------------------------------------------------------
        // BOOPSI
        //----------------------------------------------------------------------
        case OM_NEW: return VimToolbarNew(cls, obj, (struct opSet *) msg);
        //----------------------------------------------------------------------
        // Custom
        //----------------------------------------------------------------------
        case M_ID(VimToolbar, AddButton): return M_FN(VimToolbar, AddButton);
        case M_ID(VimToolbar, DisableButton):
             return M_FN(VimToolbar, DisableButton);
        //----------------------------------------------------------------------
        // Fallthrough
        //----------------------------------------------------------------------
        default: return DoSuperMethodA(cls, obj, msg);
    }
}
DISPATCH_END

//------------------------------------------------------------------------------
// VimMenu - MUI custom class handling the menu. Currently it's not possible
//           to hide the menu. This must be fixed in order to support all
//           gui options in Vim. This class does not handle the fact that Vim
//           treats menu items and buttons in the same way, there's glue for
//           that in gui_mch_add_menu and gui_mch_add_menu_item.
//------------------------------------------------------------------------------
CLASS_DEF(VimMenu)
{
    int state;
    Object *last;   // The AlwaysLast menu
};

//------------------------------------------------------------------------------
// VimMenu constants
//------------------------------------------------------------------------------
#define MUIV_VimMenu_AddMenu_AlwaysLast 303

//------------------------------------------------------------------------------
// VimMenuGrey - Enable/disable menu item
// Input:        ID - Menu item ID
//               Grey - TRUE to disable item, FALSE to enable
// Return:       TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimMenu, Grey, ID, Grey)
{
    // ID:s must be valid vim menu pointers
    if(!msg || !msg->ID)
    {
        return FALSE;
    }

    vimmenu_T *menu = (vimmenu_T *) msg->ID;

    // Ignore separators and popup menus: only the popup menu of the current
    // mode is shown, so its items don't need greying for other modes.
    if(menu_is_separator(menu->name) || gui_mui_in_popup(menu))
    {
        return FALSE;
    }

    // Some of our menu items are in fact toolbar buttons
    if(menu_is_toolbar(menu->name) ||
        (menu->parent && menu_is_toolbar(menu->parent->name)))
    {
        DoMethod(Tlb, MUIM_VimToolbar_DisableButton, (IPTR) menu,
            (IPTR) msg->Grey);
        return TRUE;
    }

    Object *m = (Object *) menu->mui_obj;

    if(!m)
    {
        return FALSE;
    }

    IPTR currentSetting;
    GetAttr(MUIA_Menuitem_Enabled, m, &currentSetting);

    // Zune handles menu item updates very inefficiently, so only update if
    // value is changed. Please note that msg->Grey is true if we're going to
    // disable the menuitem, and that currentSetting is true if the item is
    // enabled, therefore update when msg->Grey == currentSetting.
    if(currentSetting == msg->Grey)
    {
        set(m, MUIA_Menuitem_Enabled, (BOOL) msg->Grey ? FALSE : TRUE);
    }

    return TRUE;
}

//------------------------------------------------------------------------------
// VimMenuRemoveMenu - Remove menu / menu item
// Input:              ID - Menu item ID
// Return:             TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimMenu, RemoveMenu, ID)
{
    // ID:s must be valid vim menu pointers
    if(!msg || !msg->ID)
    {
        return FALSE;
    }

    vimmenu_T *menu = (vimmenu_T *) msg->ID;
    Object *m = (Object *) menu->mui_obj;

    if(!m)
    {
        return FALSE;
    }

    // A popup menu goes with its Menustrip.
    for(int i = 0; i < MENU_MODES; i++)
    {
        if(Popups[i].menu == menu)
        {
            MUI_DisposeObject(Popups[i].strip);
            Popups[i].menu = NULL;
            Popups[i].strip = NULL;
            menu->mui_obj = NULL;
            return TRUE;
        }
    }

    // Free menu item.  Vim removes the children of a menu before the menu, so
    // the menu it was added to is still there.
    Object *p = menu->parent ? (Object *) menu->parent->mui_obj : NULL;

    if(!p)
    {
        GetAttr(MUIA_Parent, m, (IPTR *) &p);
    }

    DoMethod(p ? p : me, MUIM_Family_Remove, m);
    MUI_DisposeObject(m);
    menu->mui_obj = NULL;
    return TRUE;
}

//------------------------------------------------------------------------------
// VimMenuAddSpacer - Add menu spacer
// Input:             ParentID - ID of parent menu
//                    ID - ID of spacer to add
// Return:            The created spacer on success, NULL otherwise
//------------------------------------------------------------------------------
METHOD(VimMenu, AddSpacer, ParentID, ID)
{
    // All spacers have parents (they can't be top level menus)
    Object *m = (Object *) ((vimmenu_T *) msg->ParentID)->mui_obj;

    if(!m)
    {
        return (IPTR) NULL;
    }

    // No MUI user data needed, spacers have no callback
    Object *i = MUI_NewObject(MUIC_Menuitem,
        (IPTR) MUIA_Menuitem_Title, (IPTR) NM_BARLABEL,
        TAG_END);

    if(!i)
    {
        emsg(_(e_out_of_memory));
        return (IPTR) NULL;
    }

    // Add spacer to parent menu
    DoMethod(m, MUIM_Family_AddTail, i);
    ((vimmenu_T *) msg->ID)->mui_obj = i;
    return (IPTR) i;
}

//------------------------------------------------------------------------------
// VimMenuAddMenu - Add menu to menu strip
// Input:           ParentID - ID of parent. Either a menu strip or a menu
//                  ID - ID of menu to add
//                  Label - Text label of menu
// Return:          The created menu on success, NULL otherwise
//------------------------------------------------------------------------------
METHOD(VimMenu, AddMenu, ParentID, ID, Label)
{
    // Sub menus have their own parents. Top level menus belong to us.
    Object *m = msg->ParentID ?
        (Object *) ((vimmenu_T *) msg->ParentID)->mui_obj : me;

    if(!m)
    {
        // Parent not found.
        return (IPTR) NULL;
    }

    // Vim menu type pointers used as MUI user data
    Object *i = MUI_NewObject(MUIC_Menu,
        (IPTR) MUIA_Menu_Title, (IPTR) msg->Label,
        (IPTR) MUIA_UserData, (IPTR) msg->ID, TAG_END);

    if(!i)
    {
        emsg(_(e_out_of_memory));
        return (IPTR) NULL;
    }

    // Add menu to menu strip.
    DoMethod(m, MUIM_Family_AddTail, i);
    ((vimmenu_T *) msg->ID)->mui_obj = i;

    // Make sure that the AlwaysLast menu really is last.
    if(m == me)
    {
        if(!my->last)
        {
            my->last = (Object *) DoMethod(me, MUIM_FindUData,
                (IPTR) MUIV_VimMenu_AddMenu_AlwaysLast);
        }

        if(my->last)
        {
            DoMethod(me, MUIM_Family_Remove, my->last);
            DoMethod(me, MUIM_Family_AddTail, my->last);
        }
    }

    return (IPTR) i;
}

//------------------------------------------------------------------------------
// VimMenuAddMenuItem - Add menu item to menu
// Input:               ParentID - ID of menu. Always a menu, never a strip
//                      ID - ID of menu item to add
//                      Label - Text label of item
// Return:              The created item on success, NULL otherwise
//------------------------------------------------------------------------------
METHOD(VimMenu, AddMenuItem, ParentID, ID, Label)
{
    // Menu items must have a parent menu
    Object *m = (Object *) ((vimmenu_T *) msg->ParentID)->mui_obj;

    if(!m)
    {
        // Parent not found.
        return (IPTR) NULL;
    }

    // Vim menu type pointers used as MUI user data
    Object *i = MUI_NewObject(MUIC_Menuitem,
        (IPTR) MUIA_Menuitem_Title, (IPTR) msg->Label,
        (IPTR) MUIA_UserData, (IPTR) msg->ID, TAG_END);

    if(!i)
    {
        emsg(_(e_out_of_memory));
        return (IPTR) NULL;
    }

    // Add item to menu and set callback.  Popup menu items come through
    // VimConContextMenuChoice instead.
    DoMethod(m, MUIM_Family_AddTail, i);
    ((vimmenu_T *) msg->ID)->mui_obj = i;

    if(!gui_mui_in_popup((vimmenu_T *) msg->ID))
    {
        DoMethod(i, MUIM_Notify, (IPTR) MUIA_Menuitem_Trigger,
            (IPTR) MUIV_EveryTime, (IPTR) Con, (IPTR) 2,
            (IPTR) M_ID(VimCon, Callback), (IPTR) msg->ID);
    }

    return (IPTR) i;
}

//------------------------------------------------------------------------------
// VimMenuDispatch - MUI custom class dispatcher
// Input:            See dispatched method
// Return:           See dispatched method
//------------------------------------------------------------------------------
DISPATCH(VimMenu)
{
    DISPATCH_HEAD;
    switch(msg->MethodID)
    {
        //----------------------------------------------------------------------
        // Custom
        //----------------------------------------------------------------------
        case M_ID(VimMenu, AddSpacer): return M_FN(VimMenu, AddSpacer);
        case M_ID(VimMenu, AddMenu): return M_FN(VimMenu, AddMenu);
        case M_ID(VimMenu, AddMenuItem): return M_FN(VimMenu, AddMenuItem);
        case M_ID(VimMenu, RemoveMenu): return M_FN(VimMenu, RemoveMenu);
        case M_ID(VimMenu, Grey): return M_FN(VimMenu, Grey);
        //----------------------------------------------------------------------
        // Fallthrough
        //----------------------------------------------------------------------
        default: return DoSuperMethodA(cls, obj, msg);
    }
}
DISPATCH_END

//------------------------------------------------------------------------------
// VimTabline - MUI custom class for the tab pages line, the group with the
//              Register.  Its context menu acts on the tab it was opened on.
//------------------------------------------------------------------------------
CLASS_DEF(VimTabline)
{
    int nr; // Tab page the menu was opened on, 1 for the first, 0 for none
};

//------------------------------------------------------------------------------
// VimTablineContextMenuBuild - Overloading MUIM_ContextMenuBuild, the right
//                              mouse button was pressed over the tab pages
//                              line, remember on which tab
// Input:                       See MUI docs
// Return:                      See MUI docs
//------------------------------------------------------------------------------
static IPTR VimTablineContextMenuBuild(Class *cls, Object *obj,
    struct MUIP_ContextMenuBuild *msg)
{
    struct VimTablineData *my = INST_DATA(cls,obj);
    Object *reg = Tab.reg;
    my->nr = 0;

    // The Register doesn't tell where its tabs are.  Zune gives them equal
    // shares of its width, assume that MUI does too.
    if(Tab.titles && reg && _width(reg) > 0 &&
        msg->mx >= _left(reg) && msg->mx <= _right(reg) &&
        msg->my >= _top(reg) && msg->my <= _bottom(reg))
    {
        my->nr = Tab.first + (int) ((msg->mx - _left(reg)) * Tab.count /
            _width(reg)) + 1;
    }

    return DoSuperMethodA(cls, obj, (Msg) msg);
}

//------------------------------------------------------------------------------
// VimTablineContextMenuChoice - Overloading MUIM_ContextMenuChoice, an item in
//                               the tab pages line menu was chosen
// Input:                        See MUI docs
// Return:                       TRUE
//------------------------------------------------------------------------------
static IPTR VimTablineContextMenuChoice(Class *cls, Object *obj,
    struct MUIP_ContextMenuChoice *msg)
{
    struct VimTablineData *my = INST_DATA(cls,obj);
    return DoMethod(Con, M_ID(VimCon, TabMenu), (IPTR) msg->item,
        (IPTR) my->nr);
}

//------------------------------------------------------------------------------
// VimTablineDispatch - MUI custom class dispatcher
// Input:               See dispatched method
// Return:              See dispatched method
//------------------------------------------------------------------------------
DISPATCH(VimTabline)
{
    DISPATCH_HEAD;
    switch(msg->MethodID)
    {
        //----------------------------------------------------------------------
        // MUI
        //----------------------------------------------------------------------
        case MUIM_ContextMenuBuild: return VimTablineContextMenuBuild(cls, obj,
            (struct MUIP_ContextMenuBuild *) msg);
        case MUIM_ContextMenuChoice: return VimTablineContextMenuChoice(cls,
            obj, (struct MUIP_ContextMenuChoice *) msg);
        //----------------------------------------------------------------------
        // Fallthrough
        //----------------------------------------------------------------------
        default:
            return DoSuperMethodA(cls, obj, msg);
    }
}
DISPATCH_END

//------------------------------------------------------------------------------
// VimScrollbar - MUI custom class handling Vim scrollbars.
//------------------------------------------------------------------------------
CLASS_DEF(VimScrollbar)
{
    scrollbar_T *sb;
    IPTR top, visible, weight;
    Object *grp;
};
#define MUIA_VimScrollbar_Sb 808
//------------------------------------------------------------------------------

//------------------------------------------------------------------------------
// VimScrollbarTop - Get top of scrollbar
// Input:            -
// Return:           -
//------------------------------------------------------------------------------
METHOD0(VimScrollbar, Top)
{
    return my->top;
}

//------------------------------------------------------------------------------
// VimScrollbarTop - Get scrollbar visibility
// Input:            -
// Return:           -
//------------------------------------------------------------------------------
METHOD0(VimScrollbar, Visible)
{
    return my->visible;
}

//------------------------------------------------------------------------------
// VimScrollbarDrag - Drag scrollbar
// Input:             Value - Top line
// Return:            TRUE
//------------------------------------------------------------------------------
METHOD(VimScrollbar, Drag, Value)
{
    if(!my->sb)
    {
        return FALSE;
    }

	gui_drag_scrollbar(my->sb, (int) msg->Value, FALSE);
    (void) DoMethod(Con, M_ID(VimCon, Yield));
    return TRUE;
}

//------------------------------------------------------------------------------
// VimScrollbarShow - Show / hide scrollbar.
// Input:             Show - Show or hide scrollbar.
// Return:            TRUE on state change, FALSE otherwise.
//------------------------------------------------------------------------------
METHOD(VimScrollbar, Show, Show)
{
    // Vim likes to update scrollbars even though nothing changed. Bail out if
    // nothing changed since the last invocation.
    if(my->visible == msg->Show || !my->grp)
    {
        return FALSE;
    }

    // Save new state.
    my->visible = msg->Show;

    // The bottom scrollbar belongs to the same group as the console. Don't
    // do anything about that one. Just enable / disable the scrollbar.
    if(my->sb->type == SBAR_BOTTOM)
    {
        set(me, MUIA_ShowMe, msg->Show);
        return TRUE;
    }

    if(msg->Show)
    {
        // Show scrollbar and group.
        set(me, MUIA_ShowMe, TRUE);
        set(my->grp, MUIA_ShowMe, TRUE);
        return TRUE;
    }

    struct List *lst = NULL;
    get(my->grp, MUIA_Group_ChildList, &lst);

    IPTR enable = FALSE;
    Object *cur = (Object *) lst->lh_Head;

    // The group shall be hidden if all scrollbars are hidden.
    for(Object *chl = NextObject(&cur); chl && !enable; chl = NextObject(&cur))
    {
        enable = DoMethod(chl, M_ID(VimScrollbar, Visible));
    }

    if(!enable)
    {
        // Hide group.
        set(my->grp, MUIA_ShowMe, FALSE);
    }

    // Hide scrollbar.
    set(me, MUIA_ShowMe, FALSE);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimScrollbarSortNeeded - Check if scrollbar group needs sorting
// Input:                   Object *grp - Scrollbar group
// Return:                  TRUE if group needs to be sorted, FALSE otherwise
//------------------------------------------------------------------------------
static IPTR VimScrollbarSortNeeded(Object *grp)
{
    struct List *lst = NULL;
    get(grp, MUIA_Group_ChildList, &lst);

    Object *cur = (Object *) lst->lh_Head;
    IPTR top = 0;

    for(Object *chl = NextObject(&cur); chl; chl = NextObject(&cur))
    {
        IPTR stop = DoMethod(chl, M_ID(VimScrollbar, Top));

        // Ascending order.
        if(top > stop)
        {
            return TRUE;
        }

        top = stop;
    }

    return FALSE;
}

//------------------------------------------------------------------------------
// VimScrollbarCount - Get number of objects in group
// Input:              Object *grp - Group of objects
// Return:             Number of objects in group
//------------------------------------------------------------------------------
static size_t VimScrollbarCount(Object *grp)
{
    struct List *lst = NULL;
    get(grp, MUIA_Group_ChildList, &lst);

    Object *cur = (Object *) lst->lh_Head;
    IPTR cnt = 0;

    for(Object *chl = NextObject(&cur); chl; chl = NextObject(&cur))
    {
        cnt++;
    }

    return cnt;
}

//------------------------------------------------------------------------------
// VimScrollbarOrderAll - Put the objects of a group in the order of an array
// Input:                 Object **obj - All objects of the group, ordered
//                        Object *grp - Group of objects
//                        size_t cnt - Number of objects
// Return:                -
//------------------------------------------------------------------------------
static void VimScrollbarOrderAll(Object **obj, Object *grp, size_t cnt)
{
    // MUIM_Group_Sort takes the objects in the message.  Unlike removing and
    // adding them, it doesn't clean them up and set them up again, which on
    // Zune frees and allocates their gadget IDs, see VimScrollbarRenumber.
    IPTR *msg = ALLOC_MULT(IPTR, cnt + 2);

    if(!msg)
    {
        emsg(_(e_out_of_memory));
        return;
    }

    msg[0] = MUIM_Group_Sort;

    for(size_t cur = 0; cur < cnt; cur++)
    {
        msg[cur + 1] = (IPTR) obj[cur];
    }

    msg[cnt + 1] = (IPTR) NULL;

    // Note that MUIM_Group_InitChange is already called.
    (void) DoMethodA(grp, (Msg) msg);
    vim_free(msg);
}

//------------------------------------------------------------------------------
// VimScrollbarGroupCopy - Create a shallow copy of objects in a group
// Input:                  Object *grp - Group of objects
//                         size_t cnt - Number of objects to copy
// Return:                 Object * array if success full, NULL otherwisee
//------------------------------------------------------------------------------
static Object **VimScrollbarGroupCopy(Object *grp, size_t cnt)
{
    // The array must be NULL terminated.
    Object **scs = calloc(cnt + 1, sizeof(scrollbar_T *));

    if(!scs)
    {
        emsg(_(e_out_of_memory));
        return NULL;
    }

    struct List *lst = NULL;
    get(grp, MUIA_Group_ChildList, &lst);

    Object *cur = (Object *) lst->lh_Head;
    size_t ndx = 0;

    for(Object *chl = NextObject(&cur); chl && ndx < cnt;
        chl = NextObject(&cur))
    {
        scs[ndx++] = chl;
    }

    return scs;
}

//------------------------------------------------------------------------------
// VimScrollbarSort - Sort scrollbars in group in ascending order depending on
//                    the top attribute
// Input:             Object *grp - Group of scrollbars
// Return:            -
//------------------------------------------------------------------------------
static void VimScrollbarSort(Object *grp)
{
    // Get number of objects in group.
    size_t cnt = VimScrollbarCount(grp);

    if(cnt < 2)
    {
        return;
    }

    // Create an array of object pointers.
    Object **scs = VimScrollbarGroupCopy(grp, cnt);

    // VimScrollbarGroupCopy() reported it.
    if(!scs)
    {
        return;
    }

    // Assume that the array needs sorting.
    BOOL flip = TRUE;

    while(flip)
    {
        // Assume that the array is sorted.
        flip = FALSE;
        size_t end;

        // Iterate over all object pairs.
        for(end = cnt - 1; end-- && !flip;)
        {
            // Get top value of scrollbars.
            IPTR alfa = DoMethod(scs[end], M_ID(VimScrollbar, Top)), beta =
                DoMethod(scs[end + 1], M_ID(VimScrollbar, Top));

            if(beta < alfa)
            {
                // Flip non sorted pairs.
                Object *tmp = scs[end];
                scs[end] = scs[end + 1];
                scs[end + 1] = tmp;

                // We changed something.
                flip = TRUE;
            }
        }
    }

    // Descending to ascending order.
    VimScrollbarOrderAll(scs, grp, cnt);

    // Free temporary array of object pointers.
    free(scs);
}

//------------------------------------------------------------------------------
// VimScrollbarPos - Update weight, position and order of scrollbars in group
// Input:            Top - Top of scrollbar
//                   Height - Height of scrollbar
// Return:           TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD(VimScrollbar, Pos, Top, Height)
{
    // Vim likes to update scrollbars even though nothing changed. Bail out if
    // nothing changed since the last invocation.
    if((my->top == msg->Top && my->weight == msg->Height) ||
        !my->grp || !my->sb)
    {
        return FALSE;
    }

    // The bottom scrollbar needs no weight and no position.
    if(my->sb->type == SBAR_BOTTOM)
    {
        return TRUE;
    }

    // Prepare to update weight and position.
    my->top = msg->Top;
    my->weight = msg->Height;
    DoMethod(my->grp, MUIM_Group_InitChange);

    // Test if the scrollbar is properly located.
    if(VimScrollbarSortNeeded(my->grp))
    {
        // It's not, sort parent group.
        VimScrollbarSort(my->grp);
    }

    // Give scrollbar the right proportions.
    set(me, MUIA_VertWeight, msg->Height);
    DoMethod(my->grp, MUIM_Group_ExitChange);
    return TRUE;
}

#ifdef __AROS__
//------------------------------------------------------------------------------
// Zune gives out gadget IDs that are in use once one in the middle has been
// freed: MUIM_Window_AllocGadgetID inserts a new ID after the first one above
// it instead of before it, so the next one finds the same gap.  Props with the
// same ID all follow a drag of any of them, so dragging the scrollbar of one
// Vim window scrolls others too.  Props free their ID in MUIM_Cleanup and
// allocate one in MUIM_Setup, which removing and adding objects calls.  Once
// a scrollbar has been removed, remove all of them and add them again before
// a new one is added, then Zune numbers them from 1 again.  This works while
// they are the only objects in the window with gadget IDs.
//------------------------------------------------------------------------------
static int VimScrollbarRemoved;

//------------------------------------------------------------------------------
// VimScrollbarRenumber - Remove all scrollbars and add them again, in the same
//                        order, to give them new gadget IDs
// Input:                 -
// Return:                -
//------------------------------------------------------------------------------
static void VimScrollbarRenumber(void)
{
    Object *grp[] = {Lsg, Rsg, Bsg}, **scs[3] = {NULL, NULL, NULL};
    int n = (int) ARRAY_LENGTH(grp);

    for(int i = 0; i < n; i++)
    {
        size_t cnt = VimScrollbarCount(grp[i]);
        DoMethod(grp[i], MUIM_Group_InitChange);
        scs[i] = cnt ? VimScrollbarGroupCopy(grp[i], cnt) : NULL;
    }

    // All of them first, so that Zune has no IDs left.  Con is in Bsg too.
    for(int i = 0; i < n; i++)
    {
        for(Object **o = scs[i]; o && *o; o++)
        {
            if(*o != Con)
            {
                DoMethod(grp[i], OM_REMMEMBER, *o);
            }
        }
    }

    for(int i = 0; i < n; i++)
    {
        for(Object **o = scs[i]; o && *o; o++)
        {
            if(*o != Con)
            {
                DoMethod(grp[i], OM_ADDMEMBER, *o);
            }
        }

        free(scs[i]);
        DoMethod(grp[i], MUIM_Group_ExitChange);
    }
}
#endif

//------------------------------------------------------------------------------
// VimScrollbarInstall - Insert scrollbar in the appropriate group depending
//                       on type
// Input:                -
// Return:               TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD0(VimScrollbar, Install)
{
    if(!my->sb)
    {
        return FALSE;
    }

#ifdef __AROS__
    // Don't let Zune give it a gadget ID that's in use.
    if(VimScrollbarRemoved)
    {
        VimScrollbarRenumber();
        VimScrollbarRemoved = FALSE;
    }
#endif

    // Determine where to put the scrollbar.
    my->grp = my->sb->type == SBAR_LEFT ? Lsg :
        (my->sb->type == SBAR_RIGHT ? Rsg : Bsg);

    DoMethod(my->grp, MUIM_Group_InitChange);
    DoMethod(my->grp, OM_ADDMEMBER, me);
    DoMethod(my->grp, MUIM_Group_ExitChange);
    return TRUE;
}

//------------------------------------------------------------------------------
// VimScrollbarUninstall - Remove scrollbar from parent group
// Input:                  -
// Return:                 TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
METHOD0(VimScrollbar, Uninstall)
{
    if(!my->sb || !my->grp)
    {
        return FALSE;
    }

    // Hide scrollbar before removing it.
    DoMethod(me, MUIM_VimScrollbar_Show, (IPTR) FALSE);
    DoMethod(my->grp, MUIM_Group_InitChange);
    DoMethod(my->grp, OM_REMMEMBER, me);
    DoMethod(my->grp, MUIM_Group_ExitChange);
    my->grp  = NULL;
#ifdef __AROS__
    VimScrollbarRemoved = TRUE;
#endif
    return TRUE;
}

//------------------------------------------------------------------------------
// VimScrollbarNew - Overloading OM_NEW
// Input:            See BOOPSI docs
// Return:           See BOOPSI docs
//------------------------------------------------------------------------------
static IPTR VimScrollbarNew(Class *cls, Object *obj, struct opSet *msg)
{
    // Get Vim scrollbar reference.
    scrollbar_T *sb = (scrollbar_T *) GetTagData(MUIA_VimScrollbar_Sb, 0,
        ((struct opSet *) msg)->ops_AttrList);

    struct TagItem tags[] =
    {
        { .ti_Tag = MUIA_Group_Horiz,
          .ti_Data = sb->type == SBAR_BOTTOM ? TRUE : FALSE },
        { .ti_Tag = TAG_MORE, .ti_Data = (IPTR) msg->ops_AttrList }
    };

    obj = (Object *) DoSuperMethod(cls, obj, OM_NEW, tags, NULL);

    // gui_mch_create_scrollbar() reports it.
    if(!obj)
    {
        return (IPTR) NULL;
    }

    struct VimScrollbarData *my = INST_DATA(cls,obj);

    // Hidden until Vim shows it.  Not with the tags above: Zune gives them to
    // the Prop inside too, and a Group doesn't forward MUIA_ShowMe, so the
    // Prop would never be shown.
    set(obj, MUIA_ShowMe, FALSE);

    my->sb = sb;
    sb->id = obj;
    my->visible = FALSE;
    my->weight = my->top = 0;

    // We notify ourselves when a dragging event occurs.
    DoMethod(obj, MUIM_Notify, (IPTR) MUIA_Prop_First, (IPTR) MUIV_EveryTime,
        (IPTR) obj, (IPTR) 2, (IPTR) MUIM_VimScrollbar_Drag,
        (IPTR) MUIV_TriggerValue);

    return (IPTR) obj;
}

//------------------------------------------------------------------------------
// VimScrollbarDispatch - MUI custom class dispatcher
// Input:                 See dispatched method
// Return:                See dispatched method
//------------------------------------------------------------------------------
DISPATCH(VimScrollbar)
{
    DISPATCH_HEAD;
    switch(msg->MethodID)
    {
        //----------------------------------------------------------------------
        // BOOPSI
        //----------------------------------------------------------------------
        case OM_NEW: return VimScrollbarNew(cls, obj, (struct opSet *) msg);
        //----------------------------------------------------------------------
        // Custom
        //----------------------------------------------------------------------
        case M_ID(VimScrollbar, Top): return M_FN0(VimScrollbar, Top);
        case M_ID(VimScrollbar, Visible): return M_FN0(VimScrollbar, Visible);
        case M_ID(VimScrollbar, Drag): return M_FN(VimScrollbar, Drag);
        case M_ID(VimScrollbar, Install): return M_FN0(VimScrollbar, Install);
        case M_ID(VimScrollbar, Uninstall): return M_FN0(VimScrollbar, Uninstall);
        case M_ID(VimScrollbar, Show): return M_FN(VimScrollbar, Show);
        case M_ID(VimScrollbar, Pos): return M_FN(VimScrollbar, Pos);
        //----------------------------------------------------------------------
        // Fallthrough
        //----------------------------------------------------------------------
        default:
            return DoSuperMethodA(cls, obj, msg);
    }
}
DISPATCH_END

//------------------------------------------------------------------------------
// Vim interface - The functions below, all prefixed with (gui|clip)_mch, are
//                 the interface to Vim. Most of them contain almost no code,
//                 they merely act as a proxy between the rest of Vim and
//                 the MUI classes above. Some of them contain some glue code
//                 that I for some reason did not want in any of the classes
//                 above. Some of them do more, but those are the exceptions.
//                 Quite a few of them are currently empty, some of them will
//                 be implemented in the future and some of them don't make
//                 sense in combination with MUI and will therefore remain
//                 empty until the end of time.
//------------------------------------------------------------------------------

//------------------------------------------------------------------------------
// gui_mch_set_foreground -
//------------------------------------------------------------------------------
void gui_mch_set_foreground()
{
    (void) DoMethod(Win, MUIM_Window_ToFront);
}

//------------------------------------------------------------------------------
// gui_mch_get_font - Not supported (let MUI handle this)
//------------------------------------------------------------------------------
GuiFont gui_mch_get_font(char_u *vim_font_name UNUSED, int report_error UNUSED)
{
    return (GuiFont) NULL;
}

//------------------------------------------------------------------------------
// gui_mch_get_fontname - Not supported (let MUI handle this)
//------------------------------------------------------------------------------
char_u *gui_mch_get_fontname(GuiFont font UNUSED, char_u *name UNUSED)
{
    return NULL;
}

//------------------------------------------------------------------------------
// gui_mch_free_font - Not supported (let MUI handle this)
//------------------------------------------------------------------------------
void gui_mch_free_font(GuiFont font UNUSED)
{
}

//------------------------------------------------------------------------------
// gui_mch_get_winpos
//------------------------------------------------------------------------------
int gui_mch_get_winpos(int *x, int *y)
{
    struct Window *w = NULL;

    // NULL while the window is closed (iconified).
    get(Win, MUIA_Window_Window, &w);

    if(!w)
    {
        return FAIL;
    }

    *x = w->LeftEdge;
    *y = w->TopEdge;
    return OK;
}

//------------------------------------------------------------------------------
// gui_mch_set_winpos
//------------------------------------------------------------------------------
void gui_mch_set_winpos(int x, int y)
{
    (void) DoMethod(Con, M_ID(VimCon, SetWinPos), (IPTR) x, (IPTR) y);
}

//------------------------------------------------------------------------------
// gui_mch_enable_scrollbar
//------------------------------------------------------------------------------
void gui_mch_enable_scrollbar(scrollbar_T *sb, int flag)
{
    if(!sb || !sb->id)
    {
        return;
    }

    (void) DoMethod(sb->id, M_ID(VimScrollbar, Show),
        (IPTR) (flag ? TRUE : FALSE));
}

//------------------------------------------------------------------------------
// gui_mch_create_scrollbar
//------------------------------------------------------------------------------
void gui_mch_create_scrollbar(scrollbar_T *sb, int orient UNUSED)
{
    Object *obj = NewObject(VimScrollbarClass->mcc_Class, NULL,
        (IPTR) MUIA_VimScrollbar_Sb, (IPTR) sb, TAG_END);

    if(!obj)
    {
        emsg(_(e_out_of_memory));
        return;
    }

    (void) DoMethod(obj, M_ID(VimScrollbar, Install));
}

//------------------------------------------------------------------------------
// gui_mch_set_scrollbar_thumb
//------------------------------------------------------------------------------
void gui_mch_set_scrollbar_thumb(scrollbar_T *sb, int val, int size, int max)
{
    if(!sb->id)
    {
        return;
    }

    SetAttrs(sb->id, (IPTR) MUIA_Prop_Entries, (IPTR) max,
        (IPTR) MUIA_Prop_Visible, (IPTR) size,
        (IPTR) MUIA_Prop_First, (IPTR) val, TAG_DONE);
}

//------------------------------------------------------------------------------
// gui_mch_set_scrollbar_pos
//------------------------------------------------------------------------------
void gui_mch_set_scrollbar_pos(scrollbar_T *sb, int x UNUSED, int y,
    int w UNUSED, int h)
{
    if(!sb->id || !h)
    {
        return;
    }

    (void) DoMethod(sb->id, M_ID(VimScrollbar, Pos), (IPTR) y, (IPTR) h);
}

//------------------------------------------------------------------------------
// gui_mch_get_scrollbar_xpadding
//------------------------------------------------------------------------------
int gui_mch_get_scrollbar_xpadding(void)
{
    return 0;
}

//------------------------------------------------------------------------------
// gui_mch_get_scrollbar_ypadding
//------------------------------------------------------------------------------
int gui_mch_get_scrollbar_ypadding(void)
{
    return 0;
}

//------------------------------------------------------------------------------
// gui_mch_get_rgb
//------------------------------------------------------------------------------
guicolor_T gui_mch_get_rgb(guicolor_T pixel)
{
    return pixel;
}

//------------------------------------------------------------------------------
// gui_mch_get_color
//------------------------------------------------------------------------------
guicolor_T gui_mch_get_color(char_u *name)
{
    if (name != NULL)
        return gui_get_color_cmn(name);

    return INVALCOLOR;
}

//------------------------------------------------------------------------------
// gui_mch_getmouse - Get the mouse position relative to the text area, -1, -1
//                    while the window is closed (iconified)
//------------------------------------------------------------------------------
void gui_mch_getmouse(int *x, int *y)
{
    (void) DoMethod(Con, M_ID(VimCon, GetMouse), (IPTR) x, (IPTR) y);
}

//------------------------------------------------------------------------------
// gui_mch_setmouse - Move the pointer, x and y relative to the text area
//------------------------------------------------------------------------------
void gui_mch_setmouse(int x, int y)
{
    (void) DoMethod(Con, M_ID(VimCon, SetMouse), (IPTR) x, (IPTR) y);
}

//------------------------------------------------------------------------------
// gui_mch_update - Called by ui_breakcheck() while Vim is busy.  Control isn't
//                  handed over to MUI here, only check for a break signal,
//                  like mch_breakcheck() does in console mode.
//------------------------------------------------------------------------------
void gui_mch_update(void)
{
    if(SetSignal(0L, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
    {
        got_int = TRUE;
    }
}

//------------------------------------------------------------------------------
// gui_mch_wait_for_chars - Main loop, here control is passed back and forth
//                          between Vim and our MUI classes
//
// GUI input routine called by gui_wait_for_chars().  Waits for a character
// from the keyboard.
//
//  wtime < 0         Wait forever.
//  wtime == 0        Don't wait, only handle what MUI has pending.
//  wtime > 0         Wait wtime milliseconds for a character.
//
// Returns OK if a character was found to be available within the given time,
// or FAIL otherwise.
//------------------------------------------------------------------------------
int gui_mch_wait_for_chars(int wtime)
{
    // Assume that we're idling.
    int state = MUIV_VimCon_State_Idle;

    // Commit pending menu changes before handing control over to MUI.
    gui_mui_menu_change(FALSE);

    // 'mousemodel' may have changed.
    gui_mui_popup_enable();

    // Get pointer moves only while Vim wants them, see gui_mouse_moved().
    (void) DoMethod(Con, M_ID(VimCon, Hover), (IPTR) (p_mousef || p_mousemev
#ifdef FEAT_PROP_POPUP
        || popup_uses_mouse_move
#endif
        ));

    // Wake up after wtime milliseconds.  The timer only sets a flag that
    // GetState returns, Vim isn't called from the MUI message loop.
    if(wtime > 0)
    {
        (void) DoMethod(Con, M_ID(VimCon, SetTimeout), (IPTR) wtime);
    }

    // The signals received by Wait(), MUI needs them in the next NewInput.
    IPTR sig = 0;

    // Wait until something happens.
    for(;;)
    {
        // Pass control over to MUI.
        if(DoMethod(App, MUIM_Application_NewInput, &sig) ==
            (IPTR) MUIV_Application_ReturnID_Quit)
        {
            // Quit.
            gui_shell_closed();
            break;
        }

        // Stop when MUI gave Vim something to do, before waiting for more.
        state = DoMethod(Con, M_ID(VimCon, GetState));

        if(state != MUIV_VimCon_State_Idle || wtime == 0)
        {
            break;
        }

        // No signals means that MUI wants to be called again right away, only
        // wait when MUI has nothing left to do.
        if(sig)
        {
            sig = Wait(sig | SIGBREAKF_CTRL_C);

            if(sig & SIGBREAKF_CTRL_C)
            {
                getout_preserve_modified(0);
            }
        }
    }

    // The timer repeats until it's removed.
    if(wtime > 0)
    {
        (void) DoMethod(Con, M_ID(VimCon, SetTimeout), (IPTR) 0);
    }

    // Timeout or yield.
    return state == MUIV_VimCon_State_Yield ? OK : FAIL;
}

//------------------------------------------------------------------------------
// gui_mch_set_fg_color
//------------------------------------------------------------------------------
void gui_mch_set_fg_color(guicolor_T fg)
{
    (void) DoMethod(Con, M_ID(VimCon, SetFgColor), (IPTR) fg);
}

//------------------------------------------------------------------------------
// gui_mch_set_bg_color
//------------------------------------------------------------------------------
void gui_mch_set_bg_color(guicolor_T bg)
{
    (void) DoMethod(Con, M_ID(VimCon, SetBgColor), (IPTR) bg);
}

//------------------------------------------------------------------------------
// gui_mch_set_sp_color - Not supported (no undercurl)
//------------------------------------------------------------------------------
void gui_mch_set_sp_color(guicolor_T sp UNUSED)
{
}

//------------------------------------------------------------------------------
// gui_mch_draw_string
//------------------------------------------------------------------------------
void gui_mch_draw_string(int row, int col, char_u *s, int len, int flags)
{
    (void) DoMethod(Con, M_ID(VimCon, DrawString), (IPTR) row, (IPTR) col,
        (IPTR) s, (IPTR) len,
        (IPTR) (flags & (DRAW_UNDERL|DRAW_BOLD|DRAW_TRANSP)));
}

//------------------------------------------------------------------------------
// gui_mch_enable_menu - Not supported
//------------------------------------------------------------------------------
void gui_mch_enable_menu(int flag UNUSED)
{
}

//------------------------------------------------------------------------------
// gui_mch_toggle_tearoff - Not supported
//------------------------------------------------------------------------------
void gui_mch_toggle_tearoffs(int enable UNUSED)
{
}

//------------------------------------------------------------------------------
// gui_mch_flush - Show what Vim has drawn
//------------------------------------------------------------------------------
void gui_mch_flush(void)
{
    (void) DoMethod(Con, M_ID(VimCon, Flush));
}

//------------------------------------------------------------------------------
// gui_mch_beep
//------------------------------------------------------------------------------
void gui_mch_beep(void)
{
    (void) DoMethod(Con, M_ID(VimCon, Beep));
}

//------------------------------------------------------------------------------
// gui_mch_set_shellsize
//------------------------------------------------------------------------------
void gui_mch_set_shellsize(int width, int height, int min_width UNUSED,
    int min_height UNUSED, int base_width, int base_height, int direction)
{
    // While starting the window keeps the size it opened with (a snapshot or
    // 'columns' x 'lines'), Vim gets it when it waits for input.
    if(gui.starting)
    {
        return;
    }

    (void) DoMethod(Con, M_ID(VimCon, SetShellSize),
        (IPTR) (width - base_width), (IPTR) (height - base_height),
        (IPTR) direction);
}

//------------------------------------------------------------------------------
// gui_mch_clear_block
//------------------------------------------------------------------------------
void gui_mch_clear_block(int row1, int col1, int row2, int col2)
{
    (void) DoMethod(Con, M_ID(VimCon, FillBlock), (IPTR) row1, (IPTR) col1,
        (IPTR) row2, (IPTR) col2, (IPTR) gui.back_pixel);
}

//------------------------------------------------------------------------------
// gui_mch_delete_lines
//------------------------------------------------------------------------------
void gui_mch_delete_lines(int row, int num_lines)
{
    (void) DoMethod(Con, M_ID(VimCon, DeleteLines), (IPTR) row,
        (IPTR) num_lines, (IPTR) gui.scroll_region_left,
        (IPTR) gui.scroll_region_right, (IPTR) gui.scroll_region_bot,
        (IPTR) gui.back_pixel);
}

//------------------------------------------------------------------------------
// gui_mch_insert_lines
//------------------------------------------------------------------------------
void gui_mch_insert_lines(int row, int num_lines)
{
    (void) DoMethod(Con, M_ID(VimCon, DeleteLines), (IPTR) row,
        (IPTR) -num_lines, (IPTR) gui.scroll_region_left,
        (IPTR) gui.scroll_region_right, (IPTR) gui.scroll_region_bot,
        (IPTR) gui.back_pixel);
}

//------------------------------------------------------------------------------
// gui_mch_set_font - Not supported (let MUI handle this)
//------------------------------------------------------------------------------
void gui_mch_set_font(GuiFont font UNUSED)
{
}

//------------------------------------------------------------------------------
// gui_mch_clear_all
//------------------------------------------------------------------------------
void gui_mch_clear_all()
{
    (void) DoMethod(Con, M_ID(VimCon, FillBlock), (IPTR) 0, (IPTR) 0,
        (IPTR) gui.num_rows, (IPTR) gui.num_cols, (IPTR) gui.back_pixel);
}

//------------------------------------------------------------------------------
// gui_mch_flash - Visual bell: invert the text area for "msec" milliseconds
//------------------------------------------------------------------------------
void gui_mch_flash(int msec)
{
    gui_mch_invert_rectangle(0, 0, gui.num_rows, gui.num_cols);
    gui_mch_flush();
    ui_delay((long) msec, TRUE);
    gui_mch_invert_rectangle(0, 0, gui.num_rows, gui.num_cols);
    gui_mch_flush();
}

//------------------------------------------------------------------------------
// gui_mch_set_menu_pos - Not supported (let MUI handle this)
//------------------------------------------------------------------------------
void gui_mch_set_menu_pos(int x UNUSED, int y UNUSED, int w UNUSED,
    int h UNUSED)
{
}

#ifdef __amigaos4__
static int gui_os4_init(void)
{
    if(!(MUIMasterBase = OpenLibrary("muimaster.library", 19)))
    {
        VimMessage("Error", "Failed to open muimaster.library.", "OK");
        return FALSE;
    }

    IMUIMaster = (struct MUIMasterIFace *)
        GetInterface(MUIMasterBase, "main", 1, NULL);

    if(!(CyberGfxBase = OpenLibrary("cybergraphics.library", 40)))
    {
        VimMessage("Error", "Failed to open cybergraphics.library.", "OK");
        return FALSE;
    }

    ICyberGfx= (struct CyberGfxIFace*) GetInterface(CyberGfxBase,"main", 1,
        NULL);

    return (IMUIMaster && ICyberGfx) ? OK : FAIL;
}
#endif

#ifdef __amigaos3__
static int gui_os3_init(void)
{
    if(!(MUIMasterBase = OpenLibrary("muimaster.library", 19)))
    {
        VimMessage("Error", "Failed to open muimaster.library.", "OK");
        return FAIL;
    }

    return OK;
}
#endif

//------------------------------------------------------------------------------
// gui_mch_init - Initialise the GUI
//------------------------------------------------------------------------------
int gui_mch_init(void)
{
    Object *Set = NULL, *Abo = NULL;
#ifdef __amigaos4__
    if(!gui_os4_init())
    {
        getout(1);
    }
#endif
#ifdef __amigaos3__
    if(gui_os3_init() != OK)
    {
        getout(1);
    }
#endif
    // Default colors, used when no color scheme sets 'Normal'.
    gui.norm_pixel = gui.def_norm_pixel = 0x000000;
    gui.back_pixel = gui.def_back_pixel = 0xffffff;

    static const CONST_STRPTR classes[] = {"TheBar.mcc", NULL};
    VimToolbarClass = VimConClass = VimMenuClass = VimTablineClass = NULL;

    // Create custom classes
    VimToolbarClass = MUI_CreateCustomClass(NULL, (ClassID) MUIC_TheBar, NULL,
        sizeof(struct VimToolbarData), (APTR) DISPATCH_GATE(VimToolbar));

    if(!VimToolbarClass)
    {
        VimMessage("Error", "MCC_TheBar required", "OK");
        getout(1);
    }

    VimConClass = MUI_CreateCustomClass(NULL, (ClassID) MUIC_Area, NULL,
        sizeof(struct VimConData), (APTR) DISPATCH_GATE(VimCon));
    VimMenuClass = MUI_CreateCustomClass(NULL, (ClassID) MUIC_Menustrip, NULL,
         sizeof(struct VimMenuData), (APTR) DISPATCH_GATE(VimMenu));
    VimTablineClass = MUI_CreateCustomClass(NULL, (ClassID) MUIC_Group, NULL,
        sizeof(struct VimTablineData), (APTR) DISPATCH_GATE(VimTabline));

    VimScrollbarClass = MUI_CreateCustomClass(NULL, (ClassID) MUIC_Scrollbar,
        NULL, sizeof(struct VimScrollbarData), (APTR)
        DISPATCH_GATE(VimScrollbar));

    if(!VimConClass || !VimMenuClass || !VimTablineClass ||
        !VimScrollbarClass)
    {
        VimMessage("Error", _(e_cannot_start_the_GUI), "OK");
        getout(1);
    }

    // Generate full version string
    static char vs[64];
    snprintf(vs, sizeof(vs),
#ifdef __MORPHOS__
        " "
#endif
        "Vim %d.%d.%d"
#ifdef BUILDDATE
        " (%s)"
#endif
        , VIM_VERSION_MAJOR, VIM_VERSION_MINOR, highest_patch()
#ifdef BUILDDATE
        , BUILDDATE
#endif
        );

    // The tab pages line menu.  MUI doesn't dispose context menus, we do that
    // in gui_mch_exit.
    Tbm = MUI_NewObject(MUIC_Menustrip,
        (IPTR) MUIA_Family_Child, (IPTR) MUI_NewObject(MUIC_Menu,
            (IPTR) MUIA_Menu_Title, (IPTR) "Vim",
            (IPTR) MUIA_Family_Child, (IPTR) MUI_NewObject(MUIC_Menuitem,
                (IPTR) MUIA_Menuitem_Title, (IPTR) _("Close tab"),
                (IPTR) MUIA_UserData, (IPTR) TABLINE_MENU_CLOSE,
                TAG_END),
            (IPTR) MUIA_Family_Child, (IPTR) MUI_NewObject(MUIC_Menuitem,
                (IPTR) MUIA_Menuitem_Title, (IPTR) _("New tab"),
                (IPTR) MUIA_UserData, (IPTR) TABLINE_MENU_NEW,
                TAG_END),
            (IPTR) MUIA_Family_Child, (IPTR) MUI_NewObject(MUIC_Menuitem,
                (IPTR) MUIA_Menuitem_Title, (IPTR) _("Open Tab..."),
                (IPTR) MUIA_UserData, (IPTR) TABLINE_MENU_OPEN,
                TAG_END),
            TAG_END),
        TAG_END);

    // The text area's context menu while 'mousemodel' is "popup", see Popups.
    // Never shown, VimConContextMenuBuild gives MUI the popup menu instead.
    Pop = MUI_NewObject(MUIC_Menustrip, TAG_END);

    // Set up the class hierachy
    App = MUI_NewObject(MUIC_Application,
        (IPTR) MUIA_Application_UsedClasses, (IPTR) classes,
        (IPTR) MUIA_Application_Menustrip, (IPTR) (Mnu =
            NewObject(VimMenuClass->mcc_Class, NULL,
            (IPTR) MUIA_Menustrip_Enabled, (IPTR) TRUE,
            (IPTR) MUIA_Family_Child, (IPTR) MUI_NewObject(MUIC_Menu,
                (IPTR) MUIA_Menu_Title, (IPTR) "MUI",
                    (IPTR) MUIA_UserData,
                        (IPTR) MUIV_VimMenu_AddMenu_AlwaysLast,
                    (IPTR) MUIA_Family_Child,
                        (IPTR) (Set = MUI_NewObject(MUIC_Menuitem,
                        (IPTR) MUIA_Menuitem_Title,
                            (IPTR) "MUI Settings...",
                    TAG_END)),
                    (IPTR) MUIA_Family_Child,
                        (IPTR) MUI_NewObject(MUIC_Menuitem,
                        (IPTR) MUIA_Menuitem_Title, (IPTR) NM_BARLABEL,
                    TAG_END),
                    (IPTR) MUIA_Family_Child,
                        (IPTR) (Abo = MUI_NewObject(MUIC_Menuitem,
                        (IPTR) MUIA_Menuitem_Title,
                            (IPTR) "About MUI...",
                    TAG_END)),
                TAG_END),
        TAG_END)),
        (IPTR) MUIA_Application_Base, (IPTR) "Vim",
        (IPTR) MUIA_Application_Description,
            (IPTR) "The ubiquitous editor",
        (IPTR) MUIA_Application_Title, (IPTR) "Vim",
        (IPTR) MUIA_Application_Version, (IPTR) vs,
        (IPTR) MUIA_Application_DiskObject,
#ifdef __amigaos4__
            (IPTR) GetDiskObject((STRPTR) "VIM:icons/Vim_LodsaColorsMason"),
#else
            (IPTR) GetDiskObject((STRPTR) "VIM:icons/Vim_LodsaColors"),
#endif
        (IPTR) MUIA_Application_Window, (IPTR) (Win =
            MUI_NewObject(MUIC_Window,
            (IPTR) MUIA_Window_Title, (IPTR) vs,
            (IPTR) MUIA_Window_ScreenTitle, (IPTR) vs,
            (IPTR) MUIA_Window_ID,
                (IPTR) MAKE_ID('W','D','L','A'),
            // Where :winpos in the vimrc or gvimrc put it, if anywhere.
            (IPTR) MUIA_Window_LeftEdge, (IPTR) (gui_win_x >= 0 ? gui_win_x :
                MUIV_Window_LeftEdge_Centered),
            (IPTR) MUIA_Window_TopEdge, (IPTR) (gui_win_y >= 0 ? gui_win_y :
                MUIV_Window_TopEdge_Centered),
            (IPTR) MUIA_Window_AppWindow, (IPTR) TRUE,
            (IPTR) MUIA_Window_DisableKeys, (IPTR) 0xffffffff,
            (IPTR) MUIA_Window_RootObject,
                (IPTR) MUI_NewObject(MUIC_Group,
                (IPTR) MUIA_Group_Horiz, (IPTR) FALSE,
                (IPTR) MUIA_Group_Child, (IPTR) (Tlb =
                    NewObject(VimToolbarClass->mcc_Class, NULL,
                    TAG_END)),
                // The tab pages line, only as high as it must be.
                (IPTR) MUIA_Group_Child, (IPTR) (Tbg =
                    NewObject(VimTablineClass->mcc_Class, NULL,
                    (IPTR) MUIA_ShowMe, (IPTR) FALSE,
                    (IPTR) MUIA_VertWeight, (IPTR) 0,
                    (IPTR) (Tbm ? MUIA_ContextMenu : TAG_IGNORE), (IPTR) Tbm,
                    (IPTR) MUIA_Group_Child, (IPTR) (Tab.reg =
                        gui_mui_tabline_reg(NULL, 0, 0)),
                    TAG_END)),
                (IPTR) MUIA_Group_Child,
                    (IPTR) MUI_NewObject(MUIC_Group,
                    (IPTR) MUIA_Group_Horiz, (IPTR) TRUE,
                    (IPTR) MUIA_Group_Child,
                        (IPTR) (Lsg = MUI_NewObject(MUIC_Group,
                        (IPTR) MUIA_Group_Horiz, (IPTR) FALSE,
                        (IPTR) MUIA_ShowMe, (IPTR) FALSE,
                        TAG_END)),
                    (IPTR) MUIA_Group_Child,
                        (IPTR) (Bsg = MUI_NewObject(MUIC_Group,
                        (IPTR) MUIA_Group_Horiz, (IPTR) FALSE,
                        (IPTR) MUIA_ShowMe, (IPTR) TRUE,
                        (IPTR) MUIA_Group_Child, (IPTR) (Con =
                            NewObject(VimConClass->mcc_Class, NULL,
                            TAG_END)),
                        TAG_END)),
                    (IPTR) MUIA_Group_Child,
                        (IPTR) (Rsg = MUI_NewObject(MUIC_Group,
                        (IPTR) MUIA_Group_Horiz, (IPTR) FALSE,
                        (IPTR) MUIA_ShowMe, (IPTR) FALSE,
                        TAG_END)),
                    TAG_END),
                TAG_END),
            TAG_END)),
        TAG_END);

    if(!App)
    {
        VimMessage("Error", _(e_cannot_start_the_GUI), "OK");
        getout(1);
    }

    // Open the window to finish setup, cheat (see gui_mch_open).
    set(Win, MUIA_Window_Open, TRUE);

    // Fails if MUIM_Setup fails (no screen, no memory for the bitmap).
    IPTR opened = FALSE;
    get(Win, MUIA_Window_Open, &opened);

    if(!opened)
    {
        VimMessage("Error", _(e_cannot_start_the_GUI), "OK");
        getout(1);
    }

    // We want keyboard input by default
    set(Win, MUIA_Window_DefaultObject, Con);

    // Exit application upon close request (trap this later on)
    (void) DoMethod(Win, MUIM_Notify, (IPTR) MUIA_Window_CloseRequest,
        (IPTR) TRUE, (IPTR) App, (IPTR) 2,
        (IPTR) MUIM_Application_ReturnID,
        (IPTR) MUIV_Application_ReturnID_Quit);

    // Set up drag and drop notifications
    (void) DoMethod(Win, MUIM_Notify, (IPTR) MUIA_AppMessage,
        (IPTR) MUIV_EveryTime, (IPTR) Con, (IPTR) 2,
        (IPTR) M_ID(VimCon, AppMessage), (IPTR) MUIV_TriggerValue);

    // Let us know when the window is activated or deactivated.
    (void) DoMethod(Win, MUIM_Notify, (IPTR) MUIA_Window_Activate,
        (IPTR) MUIV_EveryTime, (IPTR) Con, (IPTR) 2,
        (IPTR) M_ID(VimCon, Focus), (IPTR) MUIV_TriggerValue);

    // Let us know if the application gets iconified.
    (void) DoMethod(App, MUIM_Notify, (IPTR) MUIA_Application_Iconified,
        (IPTR) MUIV_EveryTime, (IPTR) Con, (IPTR) 2,
        (IPTR) M_ID(VimCon, IconState), (IPTR) MUIV_TriggerValue);

    // MUI specific menu parts
    if(Abo && Set)
    {
        (void) DoMethod(Abo, MUIM_Notify, (IPTR) MUIA_Menuitem_Trigger,
            (IPTR) MUIV_EveryTime, (IPTR) Con, (IPTR) 1,
            (IPTR) M_ID(VimCon, AboutMUI));
        (void) DoMethod(Set, MUIM_Notify, (IPTR) MUIA_Menuitem_Trigger,
            (IPTR) MUIV_EveryTime, (IPTR) Con, (IPTR) 1,
            (IPTR) M_ID(VimCon, MUISettings));
    }

    return OK;
}

//------------------------------------------------------------------------------
// gui_mch_prepare
//------------------------------------------------------------------------------
void gui_mch_prepare(int *argc UNUSED, char **argv UNUSED)
{
}

//------------------------------------------------------------------------------
// gui_mch_init_check
//------------------------------------------------------------------------------
int gui_mch_init_check(void)
{
    BPTR icons = Lock("VIM:icons", ACCESS_READ);

    if(!icons)
    {
        VimMessage("Warning", "Invalid VIM assign", "OK");
    }

    UnLock(icons);
    return OK;
}

//------------------------------------------------------------------------------
// gui_mch_open
//------------------------------------------------------------------------------
int gui_mch_open(void)
{
    return OK;
}

//------------------------------------------------------------------------------
// gui_mch_init_font - Not supported (let MUI handle this)
//------------------------------------------------------------------------------
int gui_mch_init_font(char_u *vim_font_name UNUSED, int fontset UNUSED)
{
    return OK;
}

//------------------------------------------------------------------------------
// gui_mch_exit
//------------------------------------------------------------------------------
void gui_mch_exit(int rc UNUSED)
{
    if(App)
    {
        // Save icon pointer
        IPTR icon = 0;
        get(App, MUIA_Application_DiskObject, &icon);

        // Stop the timeout timer, close window and destroy app
        (void) DoMethod(Con, M_ID(VimCon, SetTimeout), (IPTR) 0);
        set(Win, MUIA_Window_Open, FALSE);
        MUI_DisposeObject(App);

        // No window uses the blank pointer any more.
        if(BlankPointer)
        {
            FreeVec(BlankPointer);
            BlankPointer = NULL;
        }

        // Free icon resources, MUI won't do this
        if(icon)
        {
            FreeDiskObject((struct DiskObject *) icon);
        }
    }

    // MUI doesn't dispose context menus, and Registers don't own their titles.
    if(Tbm)
    {
        MUI_DisposeObject(Tbm);
    }

    if(Pop)
    {
        MUI_DisposeObject(Pop);
    }

    for(int i = 0; i < MENU_MODES; i++)
    {
        if(Popups[i].strip)
        {
            MUI_DisposeObject(Popups[i].strip);
            Popups[i].menu = NULL;
            Popups[i].strip = NULL;
        }
    }

    gui_mui_tabline_free(Tab.titles);

    // Destroy custom classes. Must check for NULL.
    if(VimMenuClass)
    {
        MUI_DeleteCustomClass(VimMenuClass);
    }

    if(VimTablineClass)
    {
        MUI_DeleteCustomClass(VimTablineClass);
    }

    if(VimConClass)
    {
        MUI_DeleteCustomClass(VimConClass);
    }

    if(VimToolbarClass)
    {
        MUI_DeleteCustomClass(VimToolbarClass);
    }

    if(VimScrollbarClass)
    {
        MUI_DeleteCustomClass(VimScrollbarClass);
    }

#ifdef __amigaos4__
    if(IMUIMaster)
    {
        DropInterface((struct Interface *) IMUIMaster);
        CloseLibrary((struct Library *) MUIMasterBase);
    }

    if(ICyberGfx)
    {
        DropInterface((struct Interface *) ICyberGfx);
        CloseLibrary((struct Library *) CyberGfxBase);
    }
#endif
#ifdef __amigaos3__
    if(MUIMasterBase)
    {
        CloseLibrary(MUIMasterBase);
        MUIMasterBase = NULL;
    }
#endif
}

//------------------------------------------------------------------------------
// gui_mch_draw_hollow_cursor
//------------------------------------------------------------------------------
void gui_mch_draw_hollow_cursor(guicolor_T color)
{
    (void) DoMethod(Con, M_ID(VimCon, DrawHollowCursor), (IPTR) gui.row,
        (IPTR) gui.col, (IPTR) color);
}

//------------------------------------------------------------------------------
// gui_mch_draw_part_cursor
//------------------------------------------------------------------------------
void gui_mch_draw_part_cursor(int w, int h, guicolor_T color)
{
    (void) DoMethod(Con, M_ID(VimCon, DrawPartCursor), (IPTR) gui.row,
        (IPTR) gui.col, (IPTR) w, (IPTR) h, (IPTR) color);
}

//------------------------------------------------------------------------------
// gui_mch_set_text_area_pos - Not supported (let MUI handle this)
//------------------------------------------------------------------------------
void gui_mch_set_text_area_pos(int x UNUSED, int y UNUSED, int w UNUSED,
    int h UNUSED)
{
}

//------------------------------------------------------------------------------
// gui_mch_get_screen_dimensions
//------------------------------------------------------------------------------
void gui_mch_get_screen_dimensions(int *screen_w, int *screen_h)
{
    (void) DoMethod(Con, M_ID(VimCon, GetScreenDim), (IPTR) screen_w,
        (IPTR) screen_h);
}

//------------------------------------------------------------------------------
// gui_mui_menu_change - Batch menu strip changes.  Without this, MUI may
//                       rebuild the whole Intuition menu strip for every
//                       single item added, which takes minutes on 68k when
//                       sourcing menu.vim.  The batch is closed when Vim
//                       starts waiting for input.  MUI versions without
//                       support for this (< V20) ignore the methods.  The
//                       AROS (Zune) headers lack them, nothing is batched
//                       there.
//------------------------------------------------------------------------------
#ifdef MUIM_Menustrip_InitChange
static int menu_changing = FALSE;
#endif

static void gui_mui_menu_change(int begin)
{
#ifdef MUIM_Menustrip_InitChange
    if(begin && !menu_changing)
    {
        (void) DoMethod(Mnu, MUIM_Menustrip_InitChange);
        menu_changing = TRUE;
    }
    else if(!begin && menu_changing)
    {
        menu_changing = FALSE;
        (void) DoMethod(Mnu, MUIM_Menustrip_ExitChange);
    }
#else
    (void) begin;
#endif
}

//------------------------------------------------------------------------------
// gui_mui_popup_add - Make a Menustrip for a popup menu (a "PopUp" root)
//------------------------------------------------------------------------------
static void gui_mui_popup_add(vimmenu_T *menu)
{
    int i = 0;

    while(i < MENU_MODES && Popups[i].menu)
    {
        i++;
    }

    // Vim has one for each mode, no more.
    if(i == MENU_MODES)
    {
        internal_error("gui_mui_popup_add()");
        return;
    }

    // The items go in the Menu, which has the Vim menu as user data like the
    // window's menus.
    Object *m = NULL, *s = MUI_NewObject(MUIC_Menustrip,
        (IPTR) MUIA_Family_Child, (IPTR) (m = MUI_NewObject(MUIC_Menu,
            (IPTR) MUIA_Menu_Title, (IPTR) "Vim",
            (IPTR) MUIA_UserData, (IPTR) menu,
            TAG_END)),
        TAG_END);

    if(!s)
    {
        emsg(_(e_out_of_memory));
        return;
    }

    Popups[i].menu = menu;
    Popups[i].strip = s;
    menu->mui_obj = m;
}

//------------------------------------------------------------------------------
// gui_mui_popup_strip - The Menustrip of the popup menu of the current mode,
//                       NULL if it has none or it's empty
//------------------------------------------------------------------------------
static Object *gui_mui_popup_strip(void)
{
    // What Vim appends to "PopUp" for each mode, by MENU_INDEX_ value, as
    // menu_mode_chars in menu.c.
    static const char *modes[] = {"n", "v", "s", "o", "i", "c", "tl"};
    int flag = get_menu_mode_flag();

    for(int i = 0; i < (int) ARRAY_LENGTH(modes); i++)
    {
        if(flag != 1 << i)
        {
            continue;
        }

        for(int j = 0; j < MENU_MODES; j++)
        {
            vimmenu_T *menu = Popups[j].menu;

            if(menu && menu->children && !STRCMP(menu->name + 5, modes[i]))
            {
                return Popups[j].strip;
            }
        }
    }

    return NULL;
}

//------------------------------------------------------------------------------
// gui_mui_popup_enable - The right mouse button over the text area shows the
//                        popup menu when 'mousemodel' is "popup" or
//                        "popup_setpos", the window's menus otherwise
//------------------------------------------------------------------------------
static void gui_mui_popup_enable(void)
{
    static int enabled = FALSE;
    int enable = Pop && mouse_model_popup();

    if(enable != enabled)
    {
        enabled = enable;
        set(Con, MUIA_ContextMenu, (IPTR) (enable ? Pop : NULL));
    }
}

//------------------------------------------------------------------------------
// gui_mch_add_menu
//------------------------------------------------------------------------------
void gui_mch_add_menu(vimmenu_T *menu, int index UNUSED)
{
    if(menu_is_toolbar(menu->name))
    {
        return;
    }

    // A popup menu gets a Menustrip of its own, its submenus go in it.
    if(!menu->parent && menu_is_popup(menu->name))
    {
        gui_mui_popup_add(menu);
        return;
    }

    if(!gui_mui_in_popup(menu))
    {
        gui_mui_menu_change(TRUE);
    }

    (void) DoMethod(Mnu, M_ID(VimMenu, AddMenu), (IPTR) menu->parent,
        (IPTR) menu, (IPTR) menu->dname);
}

//------------------------------------------------------------------------------
// gui_mch_add_menu_item - Since Vim treats menu items and toolbar buttons
//                         in the same way we need some code for demuxing
//                         and discarding.
//------------------------------------------------------------------------------
void gui_mch_add_menu_item(vimmenu_T *menu, int index UNUSED)
{
    vimmenu_T *p = menu->parent;

    // Menu items must have parents
    if(!p)
    {
        internal_error("gui_mch_add_menu_item()");
        return;
    }

    // Menu items can be proper menu items or toolbar buttons
    if(menu_is_toolbar(p->name) && !menu_is_separator(menu->name))
    {
        (void) DoMethod(Tlb, M_ID(VimToolbar, AddButton), (IPTR) menu,
            (IPTR) menu->iconidx);
        return;
    }

    if(!gui_mui_in_popup(menu))
    {
        gui_mui_menu_change(TRUE);
    }

    // A menu spacer?
    if(menu_is_separator(menu->name))
    {
        (void) DoMethod(Mnu, M_ID(VimMenu, AddSpacer), (IPTR) menu->parent,
            (IPTR) menu);
        return;
    }

    // A normal menu item.
    (void) DoMethod(Mnu, M_ID(VimMenu, AddMenuItem), (IPTR) menu->parent,
        (IPTR) menu, (IPTR) menu->dname);
}

//------------------------------------------------------------------------------
// gui_mch_show_toolbar
//------------------------------------------------------------------------------
void gui_mch_show_toolbar(int showit)
{
    (void) DoMethod(Tlb, MUIM_Set, (IPTR) MUIA_ShowMe, (IPTR) showit);
}

//------------------------------------------------------------------------------
// gui_mch_destroy_menu
//------------------------------------------------------------------------------
void gui_mch_destroy_menu(vimmenu_T *menu)
{
    if(!gui_mui_in_popup(menu))
    {
        gui_mui_menu_change(TRUE);
    }

    (void) DoMethod(Mnu, M_ID(VimMenu, RemoveMenu), (IPTR) menu);
}

//------------------------------------------------------------------------------
// gui_mch_menu_grey
//------------------------------------------------------------------------------
void gui_mch_menu_grey(vimmenu_T *menu, int grey)
{
    gui_mui_menu_change(TRUE);
    (void) DoMethod(Mnu, M_ID(VimMenu, Grey), (IPTR) menu, (IPTR) grey);
}

//------------------------------------------------------------------------------
// gui_mch_menu_hidden - Not supported
//------------------------------------------------------------------------------
void gui_mch_menu_hidden(vimmenu_T *menu UNUSED, int hidden UNUSED)
{
}

//------------------------------------------------------------------------------
// gui_mch_draw_menubar - Not supported (not needed)
//------------------------------------------------------------------------------
void gui_mch_draw_menubar(void)
{
}

//------------------------------------------------------------------------------
// gui_mch_show_popupmenu - Not supported (:popup).  MUI shows the popup menu
//                          itself, see VimConContextMenuBuild.
//------------------------------------------------------------------------------
void gui_mch_show_popupmenu(vimmenu_T *menu UNUSED)
{
}

//------------------------------------------------------------------------------
// gui_mch_mousehide - Hide or show the pointer ('mousehide')
//------------------------------------------------------------------------------
void gui_mch_mousehide(int hide)
{
    (void) DoMethod(Con, M_ID(VimCon, MouseHide), (IPTR) hide);
}

//------------------------------------------------------------------------------
// gui_mch_adjust_charheight - Not supported
//------------------------------------------------------------------------------
int gui_mch_adjust_charheight(void)
{
    return OK;
}

//------------------------------------------------------------------------------
// gui_mch_new_colors - Clear the text area with the new background colour
//------------------------------------------------------------------------------
void gui_mch_new_colors(void)
{
    (void) DoMethod(Con, M_ID(VimCon, Clear));
}

//------------------------------------------------------------------------------
// gui_mch_haskey - Return OK if the GUI can send the key with termcap name
//                  "name", FAIL otherwise
//------------------------------------------------------------------------------
int gui_mch_haskey(char_u *name)
{
    for(size_t i = 0; i < ARRAY_LENGTH(special_keys); i++)
    {
        if(name[0] == special_keys[i].vim_code0 &&
           name[1] == special_keys[i].vim_code1)
        {
            return OK;
        }
    }

    return FAIL;
}

//------------------------------------------------------------------------------
// gui_mch_iconify - Iconify the application (Ctrl-Z, :suspend)
//------------------------------------------------------------------------------
void gui_mch_iconify(void)
{
    set(App, MUIA_Application_Iconified, TRUE);
}

//------------------------------------------------------------------------------
// gui_mch_invert_rectangle
//------------------------------------------------------------------------------
void gui_mch_invert_rectangle(int row, int col, int nr, int nc)
{
    (void) DoMethod(Con, M_ID(VimCon, InvertRect), (IPTR) row, (IPTR) col,
        (IPTR) nr, (IPTR) nc);
}

//------------------------------------------------------------------------------
// clip_mch_own_selection - Not supported
//------------------------------------------------------------------------------
int clip_mch_own_selection(Clipboard_T *cbd UNUSED)
{
    return OK;
}

//------------------------------------------------------------------------------
// clip_mch_lose_selection - Not supported
//------------------------------------------------------------------------------
void clip_mch_lose_selection(Clipboard_T *cbd UNUSED)
{
}

//------------------------------------------------------------------------------
// clip_mch_request_selection
//------------------------------------------------------------------------------
void clip_mch_request_selection(Clipboard_T *cbd UNUSED)
{
    (void) DoMethod(Con, M_ID(VimCon, Paste), (IPTR) cbd);
}

//------------------------------------------------------------------------------
// clip_mch_set_selection
//------------------------------------------------------------------------------
void clip_mch_set_selection(Clipboard_T *cbd UNUSED)
{
    (void) DoMethod(Con, M_ID(VimCon, Copy), (IPTR) cbd);
}

//------------------------------------------------------------------------------
// gui_mch_destroy_scrollbar
//------------------------------------------------------------------------------
void gui_mch_destroy_scrollbar(scrollbar_T *sb)
{
    if(!sb || !sb->id || !DoMethod(sb->id, M_ID(VimScrollbar,
        Uninstall)))
    {
        return;
    }

    // Free uninstalled object.
    MUI_DisposeObject(sb->id);

    // Safety measure.
    sb->id = NULL;
}

//------------------------------------------------------------------------------
// gui_mui_browse_pattern - Make an AmigaDOS pattern of the first filter in a
//                          Vim browse filter, "*.c;*.h" becomes
//                          "(#?.c|#?.h)".
// Input:                   filter - "Name\tpattern;pattern\n" lines, or NULL
// Return:                  Pattern in allocated memory, NULL if there is none
//------------------------------------------------------------------------------
static char_u *gui_mui_browse_pattern(char_u *filter)
{
    char_u *p = filter ? vim_strchr(filter, '\t') : NULL;

    if(!p || *++p == NUL || *p == '\n')
    {
        return NULL;
    }

    // A character becomes at most two, plus "()" and the NUL.
    char_u *pat = alloc(STRLEN(p) * 2 + 3);

    if(!pat)
    {
        return NULL;
    }

    // More than one pattern on the line become alternatives.
    char_u *end = vim_strchr(p, '\n'), *sep = vim_strchr(p, ';'), *d = pat;
    BOOL alt = sep && (!end || sep < end);

    if(alt)
    {
        *d++ = '(';
    }

    for(; *p != NUL && *p != '\n'; p++)
    {
        if(*p == '*')
        {
            *d++ = '#';
            *d++ = '?';
        }
        else if(*p == ';')
        {
            *d++ = '|';
        }
        else
        {
            // Quote what has a meaning in an AmigaDOS pattern and not in a
            // Vim one.
            if(vim_strchr((char_u *) "#()|~%'", *p))
            {
                *d++ = '\'';
            }

            *d++ = *p;
        }
    }

    if(alt)
    {
        *d++ = ')';
    }

    *d = NUL;
    return pat;
}

//------------------------------------------------------------------------------
// gui_mch_browse - Put up a file requester.
// Returns the selected name in allocated memory, or NULL for Cancel.
// saving           select file to write
// title            title for the window
// dflt             default name
// ext              not used (extension added)
// initdir          initial directory, NULL for current dir
// filter           file name filter, only the first pattern is used
//------------------------------------------------------------------------------
char_u *gui_mch_browse(int saving, char_u *title, char_u *dflt,
    char_u *ext UNUSED, char_u *initdir, char_u *filter)
{
    char_u *pat = gui_mui_browse_pattern(filter);
    char_u *res = (char_u *) DoMethod(Con, M_ID(VimCon, Browse), (IPTR) title,
        (IPTR) initdir, (IPTR) dflt, (IPTR) pat, (IPTR) saving, (IPTR) FALSE);

    vim_free(pat);
    return res;
}

//------------------------------------------------------------------------------
// gui_mch_browsedir - Put up a drawer requester.
// Returns the absolute path of the selected drawer in allocated memory, or
// NULL for Cancel.
// title            title for the window
// initdir          initial directory, NULL for current dir
//------------------------------------------------------------------------------
char_u *gui_mch_browsedir(char_u *title, char_u *initdir)
{
    return (char_u *) DoMethod(Con, M_ID(VimCon, Browse), (IPTR) title,
        (IPTR) initdir, (IPTR) NULL, (IPTR) NULL, (IPTR) FALSE, (IPTR) TRUE);
}

//------------------------------------------------------------------------------
// gui_mch_dialog - Put up a dialog with a message and buttons.
// Returns the number of the button pressed (from 1), 0 if the dialog was
// cancelled, or -1 on failure.
// type             not used (type of dialog, for the icon)
// title            title for the window, NULL for the default
// message          text to show
// buttons          button labels separated by DLG_BUTTON_SEP
// def_but          number of the button that <CR> presses, 0 for none
// textfield        text for a text field (IOSIZE bytes), updated with the
//                  edited text, NULL for no text field
// ex_cmd           not used
//------------------------------------------------------------------------------
int gui_mch_dialog(int type UNUSED, char_u *title, char_u *message,
    char_u *buttons, int def_but, char_u *textfield, int ex_cmd UNUSED)
{
    return (int) DoMethod(Con, M_ID(VimCon, Dialog), (IPTR) title,
        (IPTR) message, (IPTR) buttons, (IPTR) def_but, (IPTR) textfield);
}

//------------------------------------------------------------------------------
// The find (0) and the replace (1) dialog, created when first used and kept
// until the application is disposed of.
//------------------------------------------------------------------------------
static struct
{
    Object *win, *what, *with, *wword, *mcase, *dir;
} Frd[2];

//------------------------------------------------------------------------------
// gui_mui_findrepl_button - Create a button for the find and replace dialogs
// Input:                    label - Label, the character after DLG_HOTKEY_CHAR
//                                   or '_' is the hotkey
// Return:                   The button, NULL on failure
//------------------------------------------------------------------------------
static Object *gui_mui_findrepl_button(char *label)
{
    char_u *lbl = vim_strsave((char_u *) label);

    if(!lbl)
    {
        return NULL;
    }

    // MUI marks the hotkey with '_'.
    for(char_u *p = lbl; *p != NUL; p++)
    {
        if(*p == DLG_HOTKEY_CHAR)
        {
            *p = '_';
        }
    }

    // The text object has its own copy of the label.
    Object *btn = MUI_MakeObject(MUIO_Button, (IPTR) lbl);
    vim_free(lbl);

    if(btn)
    {
        set(btn, MUIA_CycleChain, TRUE);
    }

    return btn;
}

//------------------------------------------------------------------------------
// gui_mui_findrepl_string - Create a text field for the find and replace
//                           dialogs
// Input:                    -
// Return:                   The text field, NULL on failure
//------------------------------------------------------------------------------
static Object *gui_mui_findrepl_string(void)
{
    return MUI_NewObject(MUIC_String,
        (IPTR) MUIA_Frame, (IPTR) MUIV_Frame_String,
        (IPTR) MUIA_CycleChain, (IPTR) TRUE,
        (IPTR) MUIA_String_MaxLen, (IPTR) IOSIZE,
        TAG_END);
}

//------------------------------------------------------------------------------
// gui_mui_findrepl_create - Create the find or the replace dialog
// Input:                    repl - TRUE for the replace dialog
// Return:                   TRUE on success, FALSE otherwise
//------------------------------------------------------------------------------
static int gui_mui_findrepl_create(int repl)
{
    // MUI doesn't copy the radio labels.
    static STRPTR dir[3];
    dir[0] = (STRPTR) _("Up");
    dir[1] = (STRPTR) _("Down");
    dir[2] = NULL;

    Object *find, *one = NULL, *all = NULL, *close;
    char *what = _("Find what:"), *with = _("Replace with:"),
         *wword = _("Match whole word only"), *mcase = _("Match case");

    // If this fails, MUI disposes of all the objects created for it.
    Object *win = MUI_NewObject(MUIC_Window,
        (IPTR) MUIA_Window_Title, (IPTR) (repl ?
            _("VIM - Search and Replace...") : _("VIM - Search...")),
        (IPTR) MUIA_Window_ID,
            (IPTR) (repl ? MAKE_ID('V','R','E','P') : MAKE_ID('V','F','N','D')),
        (IPTR) MUIA_Window_RefWindow, (IPTR) Win,
        (IPTR) MUIA_Window_LeftEdge, (IPTR) MUIV_Window_LeftEdge_Centered,
        (IPTR) MUIA_Window_TopEdge, (IPTR) MUIV_Window_TopEdge_Centered,
        (IPTR) MUIA_Window_RootObject, (IPTR) MUI_NewObject(MUIC_Group,
            (IPTR) MUIA_Group_Horiz, (IPTR) TRUE,
            // Text fields, check marks and direction.
            (IPTR) MUIA_Group_Child, (IPTR) MUI_NewObject(MUIC_Group,
                (IPTR) MUIA_Group_Child, (IPTR) MUI_NewObject(MUIC_Group,
                    (IPTR) MUIA_Group_Columns, (IPTR) 2,
                    (IPTR) MUIA_Group_Child, (IPTR) MUI_MakeObject(MUIO_Label,
                        (IPTR) what, (IPTR) MUIO_Label_DoubleFrame),
                    (IPTR) MUIA_Group_Child,
                        (IPTR) (Frd[repl].what = gui_mui_findrepl_string()),
                    (IPTR) (repl ? MUIA_Group_Child : TAG_IGNORE),
                        (IPTR) (repl ? MUI_MakeObject(MUIO_Label, (IPTR) with,
                        (IPTR) MUIO_Label_DoubleFrame) : NULL),
                    (IPTR) (repl ? MUIA_Group_Child : TAG_IGNORE),
                        (IPTR) (repl ? (Frd[repl].with =
                        gui_mui_findrepl_string()) : NULL),
                    TAG_END),
                (IPTR) MUIA_Group_Child, (IPTR) MUI_NewObject(MUIC_Group,
                    (IPTR) MUIA_Group_Horiz, (IPTR) TRUE,
                    (IPTR) MUIA_Group_Child, (IPTR) MUI_NewObject(MUIC_Group,
                        (IPTR) MUIA_Group_Columns, (IPTR) 2,
                        (IPTR) MUIA_Group_Child, (IPTR) (Frd[repl].wword =
                            MUI_MakeObject(MUIO_Checkmark, (IPTR) wword)),
                        (IPTR) MUIA_Group_Child, (IPTR) MUI_MakeObject(
                            MUIO_Label, (IPTR) wword, (IPTR)
                            (MUIO_Label_SingleFrame | MUIO_Label_LeftAligned)),
                        (IPTR) MUIA_Group_Child, (IPTR) (Frd[repl].mcase =
                            MUI_MakeObject(MUIO_Checkmark, (IPTR) mcase)),
                        (IPTR) MUIA_Group_Child, (IPTR) MUI_MakeObject(
                            MUIO_Label, (IPTR) mcase, (IPTR)
                            (MUIO_Label_SingleFrame | MUIO_Label_LeftAligned)),
                        TAG_END),
                    (IPTR) MUIA_Group_Child, (IPTR) (Frd[repl].dir =
                        MUI_NewObject(MUIC_Radio,
                        (IPTR) MUIA_Frame, (IPTR) MUIV_Frame_Group,
                        (IPTR) MUIA_FrameTitle, (IPTR) _("Direction"),
                        (IPTR) MUIA_Radio_Entries, (IPTR) dir,
                        (IPTR) MUIA_Radio_Active, (IPTR) 1,
                        (IPTR) MUIA_CycleChain, (IPTR) TRUE,
                        TAG_END)),
                    TAG_END),
                TAG_END),
            // Buttons, "Close" at the bottom.
            (IPTR) MUIA_Group_Child, (IPTR) MUI_NewObject(MUIC_Group,
                (IPTR) MUIA_Group_Child,
                    (IPTR) (find = gui_mui_findrepl_button(_("Find &Next"))),
                (IPTR) (repl ? MUIA_Group_Child : TAG_IGNORE),
                    (IPTR) (repl ? (one = gui_mui_findrepl_button(
                    _("&Replace"))) : NULL),
                (IPTR) (repl ? MUIA_Group_Child : TAG_IGNORE),
                    (IPTR) (repl ? (all = gui_mui_findrepl_button(
                    _("Replace &All"))) : NULL),
                (IPTR) MUIA_Group_Child,
                    (IPTR) MUI_NewObject(MUIC_Rectangle, TAG_END),
                (IPTR) MUIA_Group_Child,
                    (IPTR) (close = gui_mui_findrepl_button(_("_Close"))),
                TAG_END),
            TAG_END),
        TAG_END);

    if(!win)
    {
        // The objects are gone, don't leave pointers to them.
        Frd[repl].what = Frd[repl].with = Frd[repl].wword = Frd[repl].mcase =
            Frd[repl].dir = NULL;
        return FALSE;
    }

    Frd[repl].win = win;

    // <Esc>, the close gadget and "Close" hide the dialog.
    DoMethod(win, MUIM_Notify, (IPTR) MUIA_Window_CloseRequest, (IPTR) TRUE,
        (IPTR) MUIV_Notify_Self, (IPTR) 3, (IPTR) MUIM_Set,
        (IPTR) MUIA_Window_Open, (IPTR) FALSE);
    DoMethod(close, MUIM_Notify, (IPTR) MUIA_Pressed, (IPTR) FALSE,
        (IPTR) win, (IPTR) 3, (IPTR) MUIM_Set, (IPTR) MUIA_Window_Open,
        (IPTR) FALSE);

    // The buttons search and replace when Vim gets control back.
    DoMethod(find, MUIM_Notify, (IPTR) MUIA_Pressed, (IPTR) FALSE,
        (IPTR) Con, (IPTR) 2, (IPTR) M_ID(VimCon, FindRepl),
        (IPTR) (repl ? FRD_R_FINDNEXT : FRD_FINDNEXT));

    if(repl)
    {
        DoMethod(one, MUIM_Notify, (IPTR) MUIA_Pressed, (IPTR) FALSE,
            (IPTR) Con, (IPTR) 2, (IPTR) M_ID(VimCon, FindRepl),
            (IPTR) FRD_REPLACE);
        DoMethod(all, MUIM_Notify, (IPTR) MUIA_Pressed, (IPTR) FALSE,
            (IPTR) Con, (IPTR) 2, (IPTR) M_ID(VimCon, FindRepl),
            (IPTR) FRD_REPLACEALL);

        // <CR> in "Find what" goes to "Replace with", <CR> there finds the
        // next match, as in GTK.
        DoMethod(Frd[repl].what, MUIM_Notify, (IPTR) MUIA_String_Acknowledge,
            (IPTR) MUIV_EveryTime, (IPTR) win, (IPTR) 3, (IPTR) MUIM_Set,
            (IPTR) MUIA_Window_ActiveObject, (IPTR) Frd[repl].with);
        DoMethod(Frd[repl].with, MUIM_Notify, (IPTR) MUIA_String_Acknowledge,
            (IPTR) MUIV_EveryTime, (IPTR) Con, (IPTR) 2,
            (IPTR) M_ID(VimCon, FindRepl), (IPTR) FRD_R_FINDNEXT);
    }
    else
    {
        // <CR> in "Find what" finds the next match.
        DoMethod(Frd[repl].what, MUIM_Notify, (IPTR) MUIA_String_Acknowledge,
            (IPTR) MUIV_EveryTime, (IPTR) Con, (IPTR) 2,
            (IPTR) M_ID(VimCon, FindRepl), (IPTR) FRD_FINDNEXT);
    }

    DoMethod(App, OM_ADDMEMBER, win);
    return TRUE;
}

//------------------------------------------------------------------------------
// gui_mui_findrepl_open - Open the find or the replace dialog, or bring it to
//                         the front
// Input:                  arg - Text to find, empty for the last search
//                               pattern
//                         repl - TRUE for the replace dialog
// Return:                 -
//------------------------------------------------------------------------------
static void gui_mui_findrepl_open(char_u *arg, int repl)
{
    int fresh = !Frd[repl].win;

    if(fresh && !gui_mui_findrepl_create(repl))
    {
        return;
    }

    int wword = FALSE, mcase = !p_ic;
    char_u *text = get_find_dialog_text(arg, &wword, &mcase);

    // Keep what the dialog had when there's nothing to find, as GTK does.
    if(text || fresh)
    {
        set(Frd[repl].wword, MUIA_Selected, wword);
        set(Frd[repl].mcase, MUIA_Selected, mcase);
    }

    if(text)
    {
        set(Frd[repl].what, MUIA_String_Contents, text);
        vim_free(text);
    }

    set(Frd[repl].win, MUIA_Window_Open, TRUE);
    DoMethod(Frd[repl].win, MUIM_Window_ToFront);
    set(Frd[repl].win, MUIA_Window_Activate, TRUE);

    // Type what to find, or in the replace dialog what to replace it with if
    // there is something to find.
    STRPTR what = NULL;
    get(Frd[repl].what, MUIA_String_Contents, &what);
    set(Frd[repl].win, MUIA_Window_ActiveObject,
        repl && what && *what ? Frd[repl].with : Frd[repl].what);
}

//------------------------------------------------------------------------------
// gui_mui_findrepl_do - Search or replace as asked by a button in the find or
//                       the replace dialog
// Input:                type - FRD_FINDNEXT, FRD_R_FINDNEXT, FRD_REPLACE or
//                              FRD_REPLACEALL
// Return:               -
//------------------------------------------------------------------------------
static void gui_mui_findrepl_do(int type)
{
    int repl = type != FRD_FINDNEXT;

    if(!Frd[repl].win)
    {
        return;
    }

    STRPTR what = NULL, with = NULL;
    IPTR wword = FALSE, mcase = FALSE, dir = 1;

    get(Frd[repl].what, MUIA_String_Contents, &what);
    get(Frd[repl].wword, MUIA_Selected, &wword);
    get(Frd[repl].mcase, MUIA_Selected, &mcase);
    get(Frd[repl].dir, MUIA_Radio_Active, &dir);

    if(repl)
    {
        get(Frd[repl].with, MUIA_String_Contents, &with);
    }

    if(what)
    {
        gui_do_findrepl(type | (wword ? FRD_WHOLE_WORD : 0) |
            (mcase ? FRD_MATCH_CASE : 0), (char_u *) what, (char_u *) with,
            dir == 1);
    }
}

//------------------------------------------------------------------------------
// gui_mch_find_dialog - ":promptfind", open the find dialog.
//------------------------------------------------------------------------------
void gui_mch_find_dialog(exarg_T *eap)
{
    if(gui.in_use)
    {
        gui_mui_findrepl_open(eap->arg, FALSE);
    }
}

//------------------------------------------------------------------------------
// gui_mch_replace_dialog - ":promptrepl", open the replace dialog.
//------------------------------------------------------------------------------
void gui_mch_replace_dialog(exarg_T *eap)
{
    if(gui.in_use)
    {
        gui_mui_findrepl_open(eap->arg, TRUE);
    }
}

//------------------------------------------------------------------------------
// The Register class doesn't tell us how wide its tabs are, assume that a tab
// is this much wider than its title, and the whole Register that much wider
// than its tabs.
//------------------------------------------------------------------------------
#define MUIVIM_TAB_PAD 24

//------------------------------------------------------------------------------
// gui_mui_tabline_reg - Create a Register for the tab pages line
// Input:                titles - NULL terminated titles, NULL for a single
//                                empty title
//                       count - Number of titles
//                       active - Active page
// Return:               Register, NULL on failure
//------------------------------------------------------------------------------
static Object *gui_mui_tabline_reg(char **titles, int count, int active)
{
    static char *none[] = {"", NULL};

    if(!titles)
    {
        titles = none;
        count = 1;
    }

    // The titles, an empty page for each title and then the active page.
    struct TagItem *tags = ALLOC_MULT(struct TagItem, count + 3);

    if(!tags)
    {
        return NULL;
    }

    tags[0].ti_Tag = MUIA_Register_Titles;
    tags[0].ti_Data = (IPTR) titles;

    for(int i = 0; i < count; i++)
    {
        tags[i + 1].ti_Tag = MUIA_Group_Child;
        tags[i + 1].ti_Data = (IPTR) MUI_NewObject(MUIC_Rectangle, TAG_END);
    }

    tags[count + 1].ti_Tag = MUIA_Group_ActivePage;
    tags[count + 1].ti_Data = (IPTR) active;
    tags[count + 2].ti_Tag = TAG_DONE;
    tags[count + 2].ti_Data = 0;

    // MUI disposes the pages if this fails, also when a page is NULL.
    Object *reg = MUI_NewObjectA(MUIC_Register, tags);
    vim_free(tags);
    return reg;
}

//------------------------------------------------------------------------------
// gui_mui_tabline_free - Free titles of a Register in the tab pages line
// Input:                 titles - NULL terminated titles, or NULL
// Return:                -
//------------------------------------------------------------------------------
static void gui_mui_tabline_free(char **titles)
{
    if(titles)
    {
        for(char **t = titles; *t; t++)
        {
            vim_free(*t);
        }

        vim_free(titles);
    }
}

//------------------------------------------------------------------------------
// gui_mui_text_width - Width of text in pixels
// Input:               rp - RastPort with the font, NULL to use the width of
//                           Vim's font
//                      s - Text
//                      len - Length of the text in bytes
// Return:              Width in pixels
//------------------------------------------------------------------------------
static LONG gui_mui_text_width(struct RastPort *rp, char_u *s, int len)
{
    return rp ? (LONG) TextLength(rp, (STRPTR) s, len) :
        (LONG) len * gui.char_width;
}

//------------------------------------------------------------------------------
// gui_mui_tabline_title - Get the label of a tab page that fits in a tab
// Input:                  tp - Tab page
//                         rp - RastPort with the font of the tabs, NULL to
//                              use the width of Vim's font
//                         width - Width in pixels that the label must fit in
// Return:                 Allocated label, NULL if out of memory
//------------------------------------------------------------------------------
static char *gui_mui_tabline_title(tabpage_T *tp, struct RastPort *rp,
    LONG width)
{
    get_tabline_label(tp, FALSE);

    char_u *s = NameBuff;
    LONG w = gui_mui_text_width(rp, s, (int) STRLEN(s));

    if(w <= width)
    {
        return (char *) vim_strsave(s);
    }

    // Too wide, keep the end where the file name is, and show where it was
    // cut with a '<' as Vim does.
    w += gui_mui_text_width(rp, (char_u *) "<", 1);

    while(*s && w > width)
    {
        int len = mb_ptr2len(s);
        w -= gui_mui_text_width(rp, s, len);
        s += len;
    }

    return (char *) concat_str((char_u *) "<", s);
}

//------------------------------------------------------------------------------
// gui_mui_tabline_update - Show the labels of the tab pages and the current
//                          tab page in the tab pages line.  The labels are
//                          shortened to fit the window, if there are too
//                          many tab pages for that only the ones around the
//                          current one are shown.
// Input:                   -
// Return:                  -
//------------------------------------------------------------------------------
static void gui_mui_tabline_update(void)
{
    int count = 0, cur = 0;
    tabpage_T *tp;

    FOR_ALL_TABPAGES(tp)
    {
        if(tp == curtab)
        {
            cur = count;
        }

        count++;
    }

    // Measure with the font of the tabs when the window is open, everything
    // in it is set up then, otherwise guess.  It's still open when iconified,
    // but not set up.
    IPTR open = FALSE, iconified = FALSE;
    Object *root = NULL;
    struct RastPort rp, *rpp = NULL;
    LONG width = Columns * gui.char_width;

    get(Win, MUIA_Window_Open, &open);
    get(App, MUIA_Application_Iconified, &iconified);
    get(Win, MUIA_Window_RootObject, &root);

    if(open && !iconified && root && _font(Tab.reg))
    {
        InitRastPort(&rp);
        SetFont(&rp, _font(Tab.reg));
        rpp = &rp;
        width = _mwidth(root);
    }

    // The Register's own frame, then the narrowest tab worth showing.
    LONG least = MUIVIM_TAB_PAD + gui_mui_text_width(rpp, (char_u *) "<MMM",
        4);
    width -= MUIVIM_TAB_PAD;

    // Too many to show all of them, show the ones around the current one.
    // Keep showing the same ones if the current one is one of them, and not
    // at an end with more tab pages beyond it, then it's centered again.
    int n = count, first = 0;

    if(width < least * count)
    {
        n = width / least > 1 ? (int) (width / least) : 1;

        if(n == Tab.count && Tab.first + n <= count &&
            (cur > Tab.first || (cur == 0 && Tab.first == 0)) &&
            (cur < Tab.first + n - 1 || (cur == count - 1 &&
            Tab.first + n == count)))
        {
            first = Tab.first;
        }
        else
        {
            first = cur - (n - 1) / 2;
            first = first + n > count ? count - n : first;
            first = first < 0 ? 0 : first;
        }
    }

    char **titles = ALLOC_CLEAR_MULT(char *, n + 1);

    if(!titles)
    {
        return;
    }

    tp = first_tabpage;

    for(int i = 0; i < first; i++)
    {
        tp = tp->tp_next;
    }

    int same = Tab.titles && n == Tab.count && first == Tab.first;

    for(int i = 0; i < n; i++, tp = tp->tp_next)
    {
        titles[i] = gui_mui_tabline_title(tp, rpp, width / n -
            MUIVIM_TAB_PAD);

        if(!titles[i])
        {
            gui_mui_tabline_free(titles);
            return;
        }

        same = same && !STRCMP(titles[i], Tab.titles[i]);
    }

    // The same tabs, only the current one may have changed.
    if(same)
    {
        gui_mui_tabline_free(titles);
        SetAttrs(Tab.reg, (IPTR) MUIA_NoNotify, (IPTR) TRUE,
            (IPTR) MUIA_Group_ActivePage, (IPTR) (cur - first), TAG_DONE);
        return;
    }

    Object *reg = gui_mui_tabline_reg(titles, n, cur - first);

    if(!reg)
    {
        gui_mui_tabline_free(titles);
        return;
    }

    // Let us know when a tab is clicked.
    DoMethod(reg, MUIM_Notify, (IPTR) MUIA_Group_ActivePage,
        (IPTR) MUIV_EveryTime, (IPTR) Con, (IPTR) 1,
        (IPTR) M_ID(VimCon, TabSel));

    // Replace the Register, the window is laid out again.
    DoMethod(Tbg, MUIM_Group_InitChange);
    DoMethod(Tbg, OM_REMMEMBER, (IPTR) Tab.reg);
    DoMethod(Tbg, OM_ADDMEMBER, (IPTR) reg);
    DoMethod(Tbg, MUIM_Group_ExitChange);

    MUI_DisposeObject(Tab.reg);
    gui_mui_tabline_free(Tab.titles);
    Tab.reg = reg;
    Tab.titles = titles;
    Tab.first = first;
    Tab.count = n;
}

//------------------------------------------------------------------------------
// gui_mch_show_tabline - Show or hide the tab pages line
//------------------------------------------------------------------------------
void gui_mch_show_tabline(int showit)
{
    // Get the labels first, Vim makes room for the tab pages line when it's
    // shown, the window must have its final height by then.
    if(showit)
    {
        gui_mui_tabline_update();
    }

    set(Tbg, MUIA_ShowMe, showit);
#ifdef __amigaos3__
    Tab.shown = showit;
#endif
}

//------------------------------------------------------------------------------
// gui_mch_showing_tabline - Is the tab pages line shown?
//------------------------------------------------------------------------------
int gui_mch_showing_tabline(void)
{
#ifdef __amigaos3__
    return Tab.shown;
#else
    IPTR shown = FALSE;

    if(Tbg)
    {
        get(Tbg, MUIA_ShowMe, &shown);
    }

    return (int) shown;
#endif
}

//------------------------------------------------------------------------------
// gui_mch_update_tabline - Show new labels in the tab pages line
//------------------------------------------------------------------------------
void gui_mch_update_tabline(void)
{
    gui_mui_tabline_update();
}

//------------------------------------------------------------------------------
// gui_mch_set_curtab - Show tab page "nr" (1 for the first one) as the current
//                      one.  If it's not in the tab pages line, the next
//                      gui_mch_update_tabline() puts it there.
//------------------------------------------------------------------------------
void gui_mch_set_curtab(int nr)
{
    int page = nr - 1 - Tab.first;

    if(Tab.titles && page >= 0 && page < Tab.count)
    {
        SetAttrs(Tab.reg, (IPTR) MUIA_NoNotify, (IPTR) TRUE,
            (IPTR) MUIA_Group_ActivePage, (IPTR) page, TAG_DONE);
    }
}

//------------------------------------------------------------------------------
// gui_mch_set_blinking
//------------------------------------------------------------------------------
void gui_mch_set_blinking(long wait, long on, long off)
{
    (void) DoMethod(Con, M_ID(VimCon, SetBlinking), (IPTR) wait, (IPTR) on,
        (IPTR) off);
}

//------------------------------------------------------------------------------
// gui_mch_start_blink
//------------------------------------------------------------------------------
void gui_mch_start_blink(void)
{
    (void) DoMethod(Con, M_ID(VimCon, StartBlink));
}

//------------------------------------------------------------------------------
// gui_mch_stop_blink
//------------------------------------------------------------------------------
void gui_mch_stop_blink(int FIXME UNUSED)
{
    (void) DoMethod(Con, M_ID(VimCon, StopBlink));
}

//------------------------------------------------------------------------------
// gui_mch_is_blinking
//------------------------------------------------------------------------------
int gui_mch_is_blinking(void)
{
    return DoMethod(Con, M_ID(VimCon, IsBlinking));
}

//------------------------------------------------------------------------------
// gui_mch_is_blink_off
//------------------------------------------------------------------------------
int gui_mch_is_blink_off(void)
{
    return DoMethod(Con, M_ID(VimCon, IsBlinkOff));
}

//------------------------------------------------------------------------------
// gui_mch_settitle
//------------------------------------------------------------------------------
void gui_mch_settitle(char_u *title, char_u *icon UNUSED)
{
    (void) DoMethod(Con, M_ID(VimCon, SetTitle), (IPTR) title);
}
