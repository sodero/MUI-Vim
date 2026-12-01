/* vi:set ts=8 sts=4 sw=4 noet:
 *
 * VIM - Vi IMproved	by Bram Moolenaar
 *
 * Do ":help uganda"  in Vim to read copying and usage conditions.
 * Do ":help credits" in Vim to see a list of people who contributed.
 * See README.txt for an overview of the Vim source code.
 */
/*
 * os_amiga.c
 *
 * Amiga system-dependent routines.
 */

#include "vim.h"
#include "version.h"

#include <exec/exec.h>
#include <intuition/intuition.h>
#include <devices/conunit.h>
#include <workbench/startup.h>
#include <dos/dostags.h>	    // for 2.0 functions
#include <dos/dosasl.h>
#include <proto/utility.h>

// From version 4 of AmigaOS, several system structures must be allocated
// and freed using system functions. "struct AnchorPath" is one.
#ifdef __amigaos4__
# include <dos/anchorpath.h>
# include <dos/obsolete.h>
#endif

/*
 * 1M stack across the board
 */
#if defined(__amigaos4__)
static const char* __attribute__((used)) stackcookie = "$STACK: 1048576";
#else
unsigned long __stack = 1048576;
#endif

static struct FileInfoBlock *new_fib(char_u *);
static int sortcmp(const void *a, const void *b);

static BPTR		raw_in = (BPTR)NULL;
static BPTR		raw_out = (BPTR)NULL;
static struct Window	*wb_window = NULL;
static char_u		*oldwindowtitle = NULL;

static char version[] __attribute__((used)) =
    "\0$VER: Vim "
    VIM_VERSION_MAJOR_STR "."
    VIM_VERSION_MINOR_STR
#ifdef PATCHLEVEL
    "." PATCHLEVEL
#endif
#ifdef BUILDDATE
    " (" BUILDDATE ")"
#endif
    ;

#ifdef __amigaos4__
# define KPrintF DebugPrintF
#endif
#ifdef __AROS__
# ifndef KPrintF
#  define KPrintF kprintf
# endif
#endif
#define kmsg(E) KPrintF((CONST_STRPTR) "%s (%s:%d)\n", E, __func__, __LINE__);
#define HERE \
do { static int c; KPrintF("%s[%ld]:%ld\n",__func__,__LINE__,++c); } while(0)



    void
win_resize_on(void)
{
    OUT_STR_NF("\033[12{");
}

    void
win_resize_off(void)
{
    OUT_STR_NF("\033[12}");
}

    void
mch_write(char_u *p, int len)
{
    Write(raw_out, (char *)p, (long)len);
}

/*
 * mch_inchar(): low level input function.
 * Get a characters from the keyboard.
 * If time == 0 do not wait for characters.
 * If time == n wait a short time for characters.
 * If time == -1 wait forever for characters.
 *
 * Return number of characters read.
 */
    int
mch_inchar(
    char_u  *buf,
    int	    maxlen,
    long    time,		// milliseconds
    int	    tb_change_cnt UNUSED)
{
    int	    len;
    long    utime;

    if (time >= 0)
    {
	if (time == 0)
	    utime = 100L;	    // time = 0 causes problems in DOS 1.2
	else
	    utime = time * 1000L;   // convert from milli to micro secs
	if (WaitForChar(raw_in, utime) == 0)	// no character available
	    return 0;
    }
    else    // time == -1
    {
	/*
	 * If there is no character available within 2 seconds (default)
	 * write the autoscript file to disk.  Or cause the CursorHold event
	 * to be triggered.
	 */
	if (WaitForChar(raw_in, p_ut * 1000L) == 0)
	{
	    if (trigger_cursorhold() && maxlen >= 3)
	    {
		buf[0] = K_SPECIAL;
		buf[1] = KS_EXTRA;
		buf[2] = (int)KE_CURSORHOLD;
		return 3;
	    }
	    before_blocking();
#if defined(__AROS__) || defined(__MORPHOS__)
	    // No window size report on AROS and MorphOS. Check size on timeout
	    // as workaround.
	    do
		shell_resized_check();
	    while (WaitForChar(raw_in, p_ut * 1000L) == 0);
#endif
	}
    }

    for (;;)	    // repeat until we got a character
    {
	len = Read(raw_in, (char *)buf, (long)maxlen / input_conv.vc_factor);

	if (len > 0)
	{
	    // Convert from 'termencoding' to 'encoding'.
	    if (input_conv.vc_type != CONV_NONE)
		len = convert_input(buf, len, maxlen);
	    return len;
	}
    }
}

/*
 * return non-zero if a character is available
 */
    int
mch_char_avail(void)
{
    return (WaitForChar(raw_in, 100L) != 0);
}

/*
 * Return amount of memory still available in Kbyte.
 * Vim's allocations can be satisfied from any memory type, thus don't check
 * for Chip memory, it may run low with big screens while plenty of Fast
 * memory is available.
 */
    long_u
mch_avail_mem(int special UNUSED)
{
    return AvailMem(MEMF_ANY) >> 10;
}

/*
 * Waits a specified amount of time, or until input arrives if
 * flags does not have MCH_DELAY_IGNOREINPUT.
 */
    void
mch_delay(long msec, int flags)
{
    if (msec <= 0)
	return;

    if (flags & MCH_DELAY_IGNOREINPUT)
	Delay(msec / 20L);	    // Delay works with 20 msec intervals
    else
	WaitForChar(raw_in, msec * 1000L);
}

/*
 * We have no job control, fake it by starting a new shell.
 */
    void
mch_suspend(void)
{
    suspend_shell();
}

#ifndef DOS_LIBRARY
# define DOS_LIBRARY	((UBYTE *)"dos.library")
#endif

    void
mch_init(void)
{
#ifdef FEAT_GUI
    if (gui.starting)
    {
        return;
    }
#endif

    const void *req_handle = mch_disable_volume_requester();

    /*
     * Set input and output channels, unless we have opened our own window
     */
    if (raw_in == (BPTR) NULL)
    {
	raw_in = Input();
	raw_out = Output();
	/*
	 * If Input() is not interactive, then Output() will be (because of
	 * check in mch_check_win()).  Used for "Vim -".
	 * Also check the other way around, for "Vim -h | more".
	 */
	if (!IsInteractive(raw_in))
	    raw_in = raw_out;
	else if (!IsInteractive(raw_out))
	    raw_out = raw_in;
    }

    out_flush();

    mch_enable_volume_requester(req_handle);
}

static char **cmd_args;

#ifdef FEAT_GUI
/*
 * Check if we're started from Workbench.
 */
static BOOL is_wb_args(char **argv)
{
    return argv == cmd_args;
}

/*
 * Check if the GUI will be started. This runs before parse_command_name() and
 * command_line_scan(), so do what they do: "gvim", "rgvim", "evim" and "egvim"
 * start the GUI, so does "-g" unless "-v" comes after it.
 */
static BOOL is_gui_args(int argc, char **argv)
{
    char_u *name = gettail((char_u *) argv[0]);
    BOOL gui = FALSE;

    if (TOLOWER_ASC(name[0]) == 'r')
	++name;

    if (TOLOWER_ASC(name[0]) == 'g' || (TOLOWER_ASC(name[0]) == 'e' &&
	(TOLOWER_ASC(name[1]) == 'v' || TOLOWER_ASC(name[1]) == 'g')))
	gui = TRUE;

    for (int i = 1; i < argc && strcmp(argv[i], "--") != 0; ++i)
    {
	if (strcmp(argv[i], "-g") == 0)
	    gui = TRUE;
	else if (strcmp(argv[i], "-v") == 0)
	    gui = FALSE;
    }

    return gui;
}
#endif

/*
 * Free Workbench argument list.
 */
static void free_cmd_args(void)
{
    if (cmd_args == NULL)
	return;

    char **arg = cmd_args;

    while(*arg)
    {
	vim_free(*arg);
	arg++;
    }

    vim_free(cmd_args);
    cmd_args = NULL;
}

/*
 * Replace argv with the corresponding list of Workbench arguments if started
 * from WB, otherwise leave argv as it is.
 */
int get_cmd_argsA(int argc, char ***argvp)
{
    if (argc)
	return argc;

    struct WBStartup *wb = (struct WBStartup *) *argvp;

    if (!wb->sm_NumArgs)
	exit(RETURN_ERROR);

    free_cmd_args();

    cmd_args = ALLOC_CLEAR_MULT(char *, wb->sm_NumArgs + 1);

    if (cmd_args == NULL)
	exit(RETURN_ERROR);

    int i = 0;
    struct WBArg *arg = wb->sm_ArgList;
    static char path[PATH_MAX + 1];

    if (NameFromLock(arg->wa_Lock, path, PATH_MAX) &&
	AddPart(path, arg->wa_Name, PATH_MAX))
	cmd_args[i++] = (char *)vim_strsave((char_u *)path);
    else
	cmd_args[i++] = (char *)vim_strsave((char_u *)arg->wa_Name);

    while(i < wb->sm_NumArgs && cmd_args[i - 1])
    {
	if (arg[i].wa_Name[0] != '-' &&
	    NameFromLock(arg[i].wa_Lock, path, PATH_MAX) &&
	    AddPart(path, arg[i].wa_Name, PATH_MAX))
	    cmd_args[i] = (char *)vim_strsave((char_u *)path);
	else
	    cmd_args[i] = (char *)vim_strsave((char_u *)arg[i].wa_Name);
	++i;
    }

    if (cmd_args[i - 1] == NULL)
    {
	free_cmd_args();
	exit(RETURN_ERROR);
    }

    *argvp = cmd_args;
    return i;
}

/*
 * Check_win checks whether we have an interactive window.
 * If not, a new window is opened with the newcli command.
 * If we would open a window ourselves, the :sh and :! commands would not
 * work properly (Why? probably because we are then running in a background
 * CLI). This also is the best way to assure proper working in a next
 * Workbench release.
 *
 * For the -f option (foreground mode) we wait for a signal from the new CLI.
 * Otherwise the calling program would never know when editing is finished.
 */

struct Pipe
{
    BPTR handle;
    char name[NUMBUFLEN];
};

/*
 * Create and open a new pipe with "mode" (MODE_NEWFILE/MODE_OLDFILE).
 * Return open pipe or NULL on error.
 */
    static struct Pipe *
new_pipe(int mode)
{
    struct Pipe *pipe = ALLOC_CLEAR_ONE(struct Pipe);

    if (pipe == NULL)
	return pipe;

    vim_snprintf(pipe->name, sizeof(pipe->name), "PIPE:VIM%lu",
	(unsigned long) GetUniqueID());

    pipe->handle = Open(pipe->name, mode);

    if (pipe->handle != (BPTR) NULL)
	return pipe;

    vim_free(pipe);

    return NULL;
}

/*
 * Create new pipe from "pipe" with "mode" (MODE_NEWFILE/MODE_OLDFILE).
 * Return open pipe or NULL on error.
 */
    static struct Pipe *
dup_pipe(struct Pipe *pipe, int mode)
{
    struct Pipe *dup = ALLOC_CLEAR_ONE(struct Pipe);

    if (dup == NULL)
	return dup;

    STRCPY(dup->name, pipe->name);

    dup->handle = Open(dup->name, mode);

    if (dup->handle != (BPTR) NULL)
	return dup;

    vim_free(dup);

    return NULL;
}

/*
 * Close and free "pipe".
 */
    static void
free_pipe(struct Pipe *pipe)
{
    if (pipe == NULL)
	return;

    if (pipe->handle != (BPTR) NULL)
	Close(pipe->handle);

    vim_free(pipe);
}

/*
 * Read "len" bytes from "pipe" into "buf".
 * Return number of bytes read, -1 on error.
 */
    static int
read_pipe(struct Pipe *pipe, char *buf, int len)
{
    return Read(pipe->handle, buf, len);
}

/*
 * Write "len" bytes from "buf" to "pipe".
 * Return number of bytes written, -1 on error.
 */
    static int
write_pipe(struct Pipe *pipe, const void *buf, int len)
{
    return Write(pipe->handle, buf, len);
}

/*
 * Write a formatted string to "pipe".
 * Return number of bytes written, -1 on error.
 */
    static int
putf_pipe(struct Pipe *pipe, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);

    int len = vim_vsnprintf((char *) IObuff, IOSIZE, (char *) fmt, ap);

    va_end(ap);

    if (len >= IOSIZE)
	return -1;

    return write_pipe(pipe, IObuff, len);
}

/*
 * Write the string "buf" to "pipe".
 * Return number of bytes written, -1 on error.
 */
    static int
puts_pipe(struct Pipe *pipe, const char *buf)
{
    return write_pipe(pipe, buf, strlen(buf));
}

/*
 * Return the CLI number of this process.
 */
    static LONG
cli_number(void)
{
    struct Process *self = (struct Process *) FindTask(NULL);

    for (ULONG n = MaxCli(); n > 0; --n)
    {
	if (FindCliProc(n) == self)
	    return (LONG) n;
    }

    return 0;
}

/*
 * Return TRUE if this process is a background CLI.
 */
    static int
is_background_cli(void)
{
    struct CommandLineInterface *cli = Cli();

    return cli != NULL && cli->cli_Background;
}

    int
mch_check_win(int argc, char **argv)
{
#ifdef FEAT_GUI
    // Enable GUI mode if started from WB.
    if (is_wb_args(argv))
    {
        gui.starting = TRUE;
        return FAIL;
    }
#endif

    int	block = FALSE;
    char *device = NULL;

    /*
     * Scan argv[] for the "-f" and "-dev" arguments
     */
    for (int i = 1; i < argc; ++i)
    {
	if (strcmp(argv[i], "-f") == 0)
	    block = TRUE;
	else if (strcmp(argv[i], "-dev") == 0 && i < argc - 1)
	    device = argv[++i];
    }

    /*
     * If no device is specified, use interactive window, if there is one.
     * Not when only the output is interactive in a background CLI ("run vim"):
     * the shell that started it reads from the same window.
     */
    if (device == NULL && (IsInteractive(Input()) ||
	(IsInteractive(Output()) && !is_background_cli())))
	return OK;

#ifdef FEAT_GUI
    // The GUI doesn't need a window
    if (is_gui_args(argc, argv))
	return FAIL;
#endif

    if (device == NULL)
	device = "CON:////Vim/CLOSE";

    // Title can contain whitespace.
    char_u *win = vim_strsave_escaped_ext((char_u *) device,
	    (char_u *) "*\"", '*', FALSE);

    if (win == NULL)
	exit(RETURN_ERROR);

    /*
     * Trampoline shell script pipe.
     * Never abort the script, so that it always gets to the end.  With "-f" it
     * sends CTRL-E to this process when Vim returns 0, and CTRL-F otherwise.
     */
    LONG cli = cli_number();
    struct Pipe *pipe = NULL;

    if (block && cli == 0)
	goto fail;

    pipe = new_pipe(MODE_NEWFILE);

    if (pipe == NULL || puts_pipe(pipe, "failat 2147483647\n") < 0)
	goto fail;

    /*
     * Write command to script.
     */
    for (int i = 0; i < argc; ++i)
    {
	if (strcmp(argv[i], "-dev") == 0)
	{
	    ++i;
	    continue;
	}

	if (strcmp(argv[i], "-f") == 0)
	    continue;

	char_u *esc = vim_strsave_escaped_ext((char_u *) argv[i],
	    (char_u *) "*\"", '*', FALSE);

	if (esc == NULL)
	    goto fail;

	int len = putf_pipe(pipe, "\"%s\" ", esc);

	vim_free(esc);

	if (len < 0)
	    goto fail;
    }

    if (block && putf_pipe(pipe, "\nif $RC eq 0\nbreak %ld E\nelse\n"
	"break %ld F\nendif", cli, cli) < 0)
	goto fail;

    if (puts_pipe(pipe, "\nendcli\n") < 0)
	goto fail;

    vim_snprintf(IObuff, IOSIZE, "newcli <NIL: >NIL: WINDOW=\"%s\" FROM=%s",
	win, pipe->name);

    VIM_CLEAR(win);

    // The pipe keeps the script until the new CLI reads it.
    free_pipe(pipe);
    pipe = NULL;

    ULONG sig = SIGBREAKF_CTRL_C|SIGBREAKF_CTRL_E|SIGBREAKF_CTRL_F;

    SetSignal(0L, sig);

    if (SystemTags(IObuff, SYS_UserShell, TRUE, TAG_DONE) != 0)
	goto fail;

    if (!block)
	exit(RETURN_OK);

    sig = Wait(sig);

    if ((sig & SIGBREAKF_CTRL_F) != 0)
	exit(RETURN_ERROR);

    if ((sig & SIGBREAKF_CTRL_C) != 0)
	exit(RETURN_WARN);

    exit(RETURN_OK);

fail:
    vim_free(win);
    free_pipe(pipe);

    exit(RETURN_ERROR);

    // NOTREACHED
    return FAIL;
}

/*
 * Return TRUE if the input comes from a terminal, FALSE otherwise.
 * We fake there is a window, because we can always open one!
 */
    int
mch_input_isatty(void)
{
    return TRUE;
}

/*
 * In-place conversion of Unix style path to Amiga path
 */
static void mch_normalize_path(char_u *path)
{
    if (path == NULL)
        return;

    for (size_t i = 0; path[i];)
    {
        /* vim:/{1,}file -> vim:file */
        if(path[i] == ':' && path[i + 1] == '/')
        {
            for(size_t j = i + 1; path[j]; ++j)
            {
                path[j] = path[j + 1];
            }
            continue;
        }
        /* ./file -> file */
        /* vim:dir/../file -> vim:dir//file */
        if(path[i] == '.' && (path[i + 1] == '/' ||
           (path[i + 1] == '.' && path[i + 2] == '/')))
        {
            for(size_t j = i; path[j + 1]; ++j)
            {
                path[j] = path[j + 2];
            }
        }
        ++i;
    }
}

    static void
free_fib(struct FileInfoBlock *fib)
{
    FreeDosObject(DOS_FIB, fib);
}

/*
 * Get the FileInfoBlock for "name"
 * The returned structure has to be free()d.
 * Returns NULL on error.
 */
    static struct FileInfoBlock *
new_fib(char_u *name)
{
    struct FileInfoBlock *fib = AllocDosObject(DOS_FIB, 0);

    if (fib == NULL)
    {
        emsg(_(e_out_of_memory));
	return NULL;
    }

    BPTR lock = Lock(name, ACCESS_READ);

    if (lock != (BPTR) NULL)
    {
	if (Examine(lock, fib))
	{
	    UnLock(lock);
	    return fib;
	}

	UnLock(lock);
    }

    FreeDosObject(DOS_FIB, fib);
    return NULL;
}

/*
 * fname_case(): Set the case of the file name, if it already exists.
 *		 This will cause the file name to remain exactly the same
 *		 if the file system ignores, but preserves case.
 */
    void
fname_case(
    char_u	*name,
    int		size)
{
    BPTR lock = Lock(name, ACCESS_READ);

    if (lock == (BPTR) NULL)
	return;

    char_u buf[MAXPATHL];

    if (NameFromLock(lock, buf, sizeof(buf)))
    {
	if (size > 0)
	    vim_strncpy(name, buf, size - 1);
	else if (STRLEN(name) >= STRLEN(buf))
	    STRCPY(name, buf);
    }

    UnLock(lock);
}


/*
 * set the title of our window
 * icon name is not set
 */
    void
mch_settitle(char_u *title, char_u *icon UNUSED)
{
    if (title == NULL)
	return;

#ifdef FEAT_GUI
    if (gui.in_use)
    {
	gui_mch_settitle(title, NULL);
	return;
    }
#endif

    if (wb_window != NULL)
    {
	SetWindowTitles(wb_window, (UBYTE *)title, (UBYTE *)-1L);
	return;
    }

    Write(raw_out, "\033]2;", 4);
    Write(raw_out, title, STRLEN(title));
    Write(raw_out, "\007", 1);
}

/*
 * Restore the window/icon title.
 * which is one of:
 *  SAVE_RESTORE_TITLE  Just restore title
 *  SAVE_RESTORE_ICON   Just restore icon (which we don't have)
 *  SAVE_RESTORE_BOTH   Restore title and icon (which we don't have)
 */
    void
mch_restore_title(int which)
{
    if (which & SAVE_RESTORE_TITLE)
	mch_settitle(oldwindowtitle, NULL);
}

    int
mch_can_restore_title(void)
{
#if defined(__amigaos3__) || defined(__amigaos4__)
    return (wb_window != NULL);
#else
    return TRUE;
#endif
}

    int
mch_can_restore_icon(void)
{
    return FALSE;
}

    void
mch_setmouse(int on UNUSED)
{
    // TODO: implement
}

/*
 * Insert user name in s[len].
 */
    int
mch_get_user_name(char_u *s, int len)
{
    // getpwuid() may read etc:passwd (libnix); don't let a missing etc:
    // assign bring up an "insert volume" requester.
    const void	*req = mch_disable_volume_requester();
    struct passwd *pwd = getpwuid(getuid());

    mch_enable_volume_requester(req);
    if (pwd != NULL)
    {
	vim_strncpy(s, (char_u *) pwd->pw_name, len - 1);
	return OK;
    }

    *s = NUL;
    return FAIL;
}

/*
 * Insert host name is s[len].
 */
    void
mch_get_host_name(char_u *s, int len)
{
#if !defined(__AROS__)
    gethostname((char *)s, len);
#else
    vim_strncpy(s, (char_u *)"amiga", len - 1);
#endif
}

/*
 * return process ID
 */
    long
mch_get_pid(void)
{
    return (long) getpid();
}

/*
 * Get name of current directory into buffer 'buf' of length 'len' bytes.
 * Return OK for success, FAIL for failure.
 */
    int
mch_dirname(char_u *buf, int len)
{
    BPTR lock = CurrentDir((BPTR) 0);

    int status = NameFromLock(lock, buf, len) ? OK : FAIL;

    CurrentDir(lock);

    return status;
}

/*
 * get absolute file name into buffer 'buf' of length 'len' bytes
 *
 * return FAIL for failure, OK otherwise
 */
    int
mch_FullName(
    char_u	*fname,
    char_u	*buf,
    int		len,
    int		force)
{
    BPTR	l;
    int		retval = FAIL;
    int		i;

    const void *req_handle = mch_disable_volume_requester();

    // Lock the file.  If it exists, we can get the exact name.
    if ((l = Lock(fname, ACCESS_READ)) != (BPTR) 0)
    {
	retval = NameFromLock(l, buf, len - 1) ? OK : FAIL;
	UnLock(l);
    }
    else if (force || !mch_isFullName(fname))	    // not a full path yet
    {
	/*
	 * If the file cannot be locked (doesn't exist), try to lock the
	 * current directory and concatenate the file name.
	 */
	if ((l = Lock((UBYTE *)"", (long)ACCESS_READ)) != (BPTR) 0)
	{
	    retval = NameFromLock(l, buf, len) ? OK : FAIL;
	    UnLock(l);
	    if (retval == OK)
	    {
		i = STRLEN(buf);
		// Concatenate the fname to the directory.  Don't add a slash
		// if fname is empty, but do change "" to "/".
		if (i == 0 || *fname != NUL)
		{
		    if (i < len - 1 && (i == 0 || buf[i - 1] != ':'))
			buf[i++] = '/';
		    vim_strncpy(buf + i, fname, len - i - 1);
		}
	    }
	}
    }

    mch_enable_volume_requester(req_handle);

    if (*buf == 0 || *buf == ':')
	retval = FAIL;	// something failed; use the file name
			//
    return retval;
}

/*
 * Return TRUE if "fname" does not depend on the current directory.
 */
    int
mch_isFullName(char_u *fname)
{
    return (vim_strchr(fname, ':') != NULL && *fname != ':');
}

/*
 * get file permissions for 'name'
 * Returns -1 when it doesn't exist.
 */
    long
mch_getperm(char_u *name)
{
    struct FileInfoBlock    *fib;
    long		    retval = -1;

//    KPrintF("permname:%s\n", name);

    fib = new_fib(name);

 //   KPrintF("fib:%p\n", fib);

    if (fib == NULL)
	return -1;

    retval = fib->fib_Protection;

  //  KPrintF("retval:%ld\n", retval);

    free_fib(fib);

    return retval;
}

/*
 * set file permission for 'name' to 'perm'
 *
 * return FAIL for failure, OK otherwise
 */
    int
mch_setperm(char_u *name, long perm)
{
    perm &= ~FIBF_ARCHIVE;		// reset archived bit
    return (SetProtection((UBYTE *)name, (long)perm) ? OK : FAIL);
}

/*
 * Set hidden flag for "name".
 */
    void
mch_hide(char_u *name UNUSED)
{
    // can't hide a file
}

/*
 * return FALSE if "name" is not a directory
 * return TRUE if "name" is a directory.
 * return FALSE for error.
 */
    int
mch_isdir(char_u *name)
{
    struct FileInfoBlock    *fib;
    int			    retval = FALSE;

    fib = new_fib(name);

    if (fib == NULL)
	return FALSE;

#ifdef __amigaos4__
    retval = (FIB_IS_DRAWER(fib)) ? TRUE : FALSE;
#else
    retval = ((fib->fib_DirEntryType >= 0) ? TRUE : FALSE);
#endif
    free_fib(fib);
    return retval;
}

/*
 * Create directory "name".
 */
    int
mch_mkdir(char_u *name)
{
    BPTR lock = CreateDir(name);

    if (lock == (BPTR) NULL)
	return -1;

    UnLock(lock);
    return 0;
}

    const void *
mch_disable_volume_requester(void)
{
    struct Process *proc = (struct Process *) FindTask(0L);
    void *req_handle = proc->pr_WindowPtr;

    proc->pr_WindowPtr = (APTR) -1L;

    return req_handle;
}

    void
mch_enable_volume_requester(const void *req_handle)
{
    struct Process *proc = (struct Process *) FindTask(0L);
    proc->pr_WindowPtr = (APTR) req_handle;
}

/*
 * Return 1 if "name" can be executed, 0 if not.
 * If "use_path" is FALSE only check if "name" is executable.
 * Return -1 if unknown.
 */
    int
mch_can_exe(char_u *name, char_u **path UNUSED, int use_path)
{
    int exe = -1;
#ifdef __amigaos4__
    // Load file sections using elf.library or hunk.library.
    BPTR seg = LoadSeg(name);

    if (seg && GetSegListInfoTags(seg, GSLI_Native, NULL, TAG_DONE) !=
	GetSegListInfoTags(seg, GSLI_68KHUNK, NULL, TAG_DONE))
    {
	// Test if file permissions allow execution.
	struct ExamineData *exd = ExamineObjectTags(EX_StringNameInput, name);

	exe = (exd && !(exd->Protection & EXDF_NO_EXECUTE)) ? 1 : 0;
	FreeDosObject(DOS_EXAMINEDATA, exd);
    }
    else
    {
	exe = 0;
    }

    UnLoadSeg(seg);

    // Search for executable in path if applicable.
    if (!exe && use_path)
    {
	// Save current working dir.
	BPTR cwd = GetCurrentDir();
	struct PathNode *head = DupCmdPathList(NULL);

	// For each entry, recur to check for executable.
	for (struct PathNode *tail = head; !exe && tail;
	     tail = (struct PathNode *) BADDR(tail->pn_Next))
	{
	    SetCurrentDir(tail->pn_Lock);
	    exe = mch_can_exe(name, path, 0);
	}

	// Go back to where we were.
	FreeCmdPathList(head);
	SetCurrentDir(cwd);
    }
#endif
    return exe;
}

/*
 * Check what "name" is:
 * NODE_NORMAL: file or directory (or doesn't exist)
 * NODE_WRITABLE: writable device, socket, fifo, etc.
 * NODE_OTHER: non-writable things
 */
    int
mch_nodetype(char_u *name UNUSED)
{
    // TODO
    return NODE_NORMAL;
}

    void
mch_early_init(void)
{
}

/*
 * Careful: mch_exit() may be called before mch_init()!
 */
    void
mch_exit(int r)
{
    free_cmd_args();
    exiting = TRUE;

#ifdef FEAT_GUI
    if (gui.in_use)
    {
       ml_close_all(TRUE);	    /* remove all memfiles */
       gui_exit(r);
       exit(r);
    }
#endif
    if (raw_in)			    /* put terminal in 'normal' mode */
    {
	settmode(TMODE_COOK);
	stoptermcap();
    }

    out_char('\n');

    if (raw_out && term_console)
    {
	win_resize_off();	    // window resize events de-activated
	out_flush();
    }

    mch_restore_title(SAVE_RESTORE_BOTH);    // restore window title

    ml_close_all(TRUE);		    // remove all memfiles

    if (r)
	printf(_("Vim exiting with %d\n"), r); // somehow this makes :cq work!?
					       //
    exit(r);
}

/*
 * Function mch_settmode() - Convert the specified file pointer to 'raw' or
 * 'cooked' mode. This only works on TTY's.
 *
 * Raw: keeps DOS from translating keys for you, also (BIG WIN) it means
 *	getch() will return immediately rather than wait for a return. You
 *	lose editing features though.
 *
 * Cooked: This function returns the designate file pointer to its normal,
 *	wait for a <CR> mode. This is exactly like raw() except that
 *	it sends a 0 to the console to make it back into a CON: from a RAW:
 */
    void
mch_settmode(tmode_T tmode)
{
    if (!SetMode(raw_in, tmode == TMODE_RAW ? 1 : 0))
	mch_errmsg(_("Cannot change console mode\n"));
}

/*
 * Get console size on AROS and MorphOS.
 * Return FAIL for failure, OK otherwise
 */
    static int
get_shellsize_fallback(void)
{
    int ret = FAIL;

    // Save current console mode.
    int old_tmode = cur_tmode;

    // Set RAW mode.
    mch_settmode(TMODE_RAW);

    // Size request
    char ctrl[] = "\x9b""0 q";

    if (Write(raw_out, ctrl, sizeof(ctrl) - 1) == sizeof(ctrl) - 1)
    {
	char format[] = "\x9b""1;1;%d;%d r";
	char reply[sizeof(format) + 2 * sizeof(VIM_TOSTR(INT_MAX))] = { 0 };

	// Read return sequence from input.
	if (WaitForChar(raw_in, 1000000L) &&
            Read(raw_in, reply, sizeof(reply) - 1) > 0)
	{
	    int rows, cols;

	    // Parse result and set Vim globals.
	    if (sscanf(reply, format, &rows, &cols) == 2)
	    {
		Rows = rows;
		Columns = cols;
		ret = OK;
	    }
	}
    }

    // Restore console mode.
    mch_settmode(old_tmode);
    return ret;
}

    static struct InfoData *
new_infodata(void)
{
#ifdef __amigaos4__
    return AllocDosObject(DOS_INFODATA, 0);
#else
    return ALLOC_ONE(struct InfoData);
#endif
}

    static void
free_infodata(struct InfoData *id)
{
#ifdef __amigaos4__
    FreeDosObject(DOS_INFODATA, id);
#else
    vim_free(id);
#endif
}

    static struct Window *
get_window(struct InfoData *id)
{
    if (id == NULL)
	return NULL;

    return (struct Window *) id->id_VolumeNode;
}

    static struct InfoData *
new_window_infodata(BPTR handle)
{
    if (handle == (BPTR) NULL)
	return NULL;

    struct MsgPort *port = (struct MsgPort *)
	((struct FileHandle *) (BADDR(handle)))->fh_Type;

    if (port == NULL)
	return NULL;

    struct InfoData *id = new_infodata();

    if (id == NULL)
	return NULL;

    if (!DoPkt(port, ACTION_DISK_INFO, MKBADDR(id), 0L, 0L, 0L, 0L))
    {
	free_infodata(id);
	return NULL;
    }

    return id;
}

    static void
free_window_infodata(struct InfoData *id)
{
    free_infodata(id);
}

    static struct ConUnit *
get_console(struct InfoData *id)
{
    if (id == NULL)
	return NULL;

    struct IOStdReq *req = (struct IOStdReq *) id->id_InUse;

    if (req == NULL)
	return NULL;

    return (struct ConUnit *) req->io_Unit;
}

/*
 * Get console size on AmigaOS
 * return FAIL for failure, OK otherwise
 */
    int
mch_get_shellsize(void)
{
    static int have_size = FALSE;
    int keep_size = FALSE;

#ifdef FEAT_GUI
    if (gui.in_use || gui.starting)
    {
        return FAIL;
    }
#endif

    if (!term_console)
        return FAIL;

    term_console = FALSE;

    struct InfoData *id = new_window_infodata(raw_out);

    if (id == NULL)
	return FAIL;

    wb_window = get_window(id);

    if (wb_window != NULL && oldwindowtitle == NULL)
	oldwindowtitle = (char_u *) wb_window->Title;

    struct ConUnit *con = wb_window != NULL ? get_console(id) : NULL;

    if (con != NULL)
    {
	Rows = con->cu_YMax + 1;
	Columns = con->cu_XMax + 1;
	term_console = TRUE;
    }
    else if (get_shellsize_fallback() == OK)
	term_console = TRUE;
    else if (have_size)
    {
	term_console = TRUE;
	keep_size = TRUE;
    }

    free_window_infodata(id);

    if (keep_size)
	return FAIL;

    if (!term_console)
    {
	// Not a window, maybe aux device terminal type should be set
	Rows = 24;
	Columns = 80;
	return FAIL;
    }

    have_size = TRUE;
    return OK;
}

/*
 * Try to set the real window size to Rows and Columns.
 */
    void
mch_set_shellsize(void)
{
    if (!term_console)
	return;

    struct InfoData *id = new_window_infodata(raw_out);

    if (id == NULL)
	return;

    struct Window *win = get_window(id);
    struct ConUnit *con = get_console(id);

    if (win && con)
    {
	int dx = (Columns - con->cu_XMax - 1) * con->cu_XRSize;
	int dy = (Rows - con->cu_YMax - 1) * con->cu_YRSize;

	SizeWindow(win, dx, dy);
    }

    free_window_infodata(id);
}

/*
 * Rows and/or Columns has changed.
 */
    void
mch_new_shellsize(void)
{
    // Reset console
    out_str((char_u *)"\033c");
    out_flush();
}

/*
 * Get terminal cell size.
 */
    void
mch_calc_cell_size(struct cellsize *cs_out)
{
    /* Not supported. */
    cs_out->cs_xpixel = -1;
    cs_out->cs_ypixel = -1;
}

/*
 * Start shell and get output from pipe.
 * Return error number for failure, 0 otherwise
 */
    static int
mch_call_shell_pipe(char_u *cmd, int options)
{
    if (options & (SHELL_SILENT | SHELL_FILTER))
	return SystemTags((UBYTE *)cmd, TAG_DONE);

    int retval = -1;
    struct Pipe *pipe = new_pipe(MODE_NEWFILE);

    if (pipe == NULL)
	return retval;

    // Open the read end before the command starts.  If the command ends first
    // without output, AROS discards the empty pipe.
    struct Pipe *output = dup_pipe(pipe, MODE_OLDFILE);

    if (output == NULL)
    {
	free_pipe(pipe);
	return retval;
    }

    BPTR nil = Open("NIL:", MODE_OLDFILE);

    if (nil != (BPTR) NULL)
    {
	if (SystemTags((UBYTE *) cmd, SYS_Input, nil, SYS_Output,
	    pipe->handle, SYS_Asynch, TRUE, TAG_DONE) != -1)
	{
	    // No longer owned by this process
	    pipe->handle = (BPTR) NULL;

	    retval = 0;
	    screenclear();

	    for (int n = read_pipe(output, (char *) IObuff, IOSIZE - 1);
		 n > 0; n = read_pipe(output, (char *) IObuff, IOSIZE - 1))
	    {
		IObuff[n] = NUL;
		msg_puts(IObuff);
	    }

	    out_flush();
	}
	else
	{
	    // Still owned by this process
	    Close(nil);
	}
    }

    free_pipe(output);
    free_pipe(pipe);

    return retval;
}

/*
 * Call shell.
 * Return error number for failure, 0 otherwise
 */
    int
mch_call_shell(char_u *cmd, int	options)
{
    int	retval;

    BPTR mydir = Lock((UBYTE *)"", (long)ACCESS_READ);

    if ((mydir = CurrentDir(mydir)) != 0)
	UnLock(mydir);

    if (cmd == NULL)
	return SystemTags("newcli", TAG_DONE);

    retval = mch_call_shell_pipe(cmd, options);

    if (retval != -1)
	retval = 0;

    resettitle();

    return retval;
}

/*
 * check for an "interrupt signal"
 * We only react to a CTRL-C, but also clear the other break signals to avoid
 * trouble with lattice-c programs.
 */
    void
mch_breakcheck(int force UNUSED)
{
   if (SetSignal(0L, (long)(SIGBREAKF_CTRL_C|SIGBREAKF_CTRL_D|SIGBREAKF_CTRL_E|SIGBREAKF_CTRL_F)) & SIGBREAKF_CTRL_C)
	got_int = TRUE;
}

/*
 * mch_expandpath() - this code does wild-card pattern matching using the
 *		      MatchFirst() and MatchNext() routines.
 *
 * "pat" has backslashes before chars that are not to be expanded.
 * Returns the number of matches found.
 *
 * This is based on WildDemo2.c (found in arp1.1 distribution).
 * That code's copyright follows:
 *	Copyright (c) 1987, Scott Ballantyne
 *	Use and abuse as you please.
 */

#ifdef __amigaos4__
# define ANCHOR_BUF_SIZE 1024
#else
# define ANCHOR_BUF_SIZE (512)
# define ANCHOR_SIZE (sizeof(struct AnchorPath) + ANCHOR_BUF_SIZE)
#endif

    int
mch_expandpath(
    garray_T	*gap,
    char_u	*pat,
    int		flags)		// EW_* flags
{
    struct AnchorPath	*Anchor;
    LONG		Result;
    char_u		*starbuf, *sp, *dp;
    int			start_len;
    int			matches;
#ifdef __amigaos4__
    struct TagItem AnchorTags[] = {
	{ADO_Strlen, ANCHOR_BUF_SIZE},
	{ADO_Flags, APF_DODOT|APF_DOWILD|APF_MultiAssigns},
	{TAG_DONE, 0L}
    };
#endif

    mch_normalize_path(pat);

    start_len = gap->ga_len;

    // Get our AnchorBase
#ifdef __amigaos4__
    Anchor = AllocDosObject(DOS_ANCHORPATH, AnchorTags);
#else
    Anchor = alloc_clear(ANCHOR_SIZE);
#endif
    if (Anchor == NULL)
	return 0;

#ifndef __amigaos4__
    Anchor->ap_Strlen = ANCHOR_BUF_SIZE;  // ap_Length not supported anymore
# ifdef APF_DODOT
    Anchor->ap_Flags = APF_DODOT | APF_DOWILD;	// allow '.' for current dir
# else
    Anchor->ap_Flags = APF_DoDot | APF_DoWild;	// allow '.' for current dir
# endif
#endif

    // hack to replace '*' by '#?'
    starbuf = alloc(2 * STRLEN(pat) + 1);

    if (starbuf == NULL)
	goto Return;

    for (sp = pat, dp = starbuf; *sp; ++sp)
    {
	if (*sp == '*')
	{
	    *dp++ = '#';
	    *dp++ = '?';
	}
	else
	    *dp++ = *sp;
    }

    *dp = NUL;
    Result = MatchFirst((UBYTE *)starbuf, Anchor);
    vim_free(starbuf);

    /*
     * Loop to get all matches.
     */
    while (Result == 0)
    {
#ifdef __amigaos4__
	addfile(gap, (char_u *)Anchor->ap_Buffer, flags);
#else
	addfile(gap, (char_u *)Anchor->ap_Buf, flags);
#endif
	Result = MatchNext(Anchor);
    }

    matches = gap->ga_len - start_len;

    if (Result == ERROR_BUFFER_OVERFLOW)
	emsg(_("ANCHOR_BUF_SIZE too small."));
    else if (matches == 0 && Result != ERROR_OBJECT_NOT_FOUND
			  && Result != ERROR_DEVICE_NOT_MOUNTED
			  && Result != ERROR_NO_MORE_ENTRIES)
	emsg(_("I/O ERROR"));

    /*
     * Sort the files for this pattern.
     */
    if (matches)
	qsort((void *)(((char_u **)gap->ga_data) + start_len),
				  (size_t)matches, sizeof(char_u *), sortcmp);

    // Free the wildcard stuff
    MatchEnd(Anchor);

Return:
#ifdef __amigaos4__
    FreeDosObject(DOS_ANCHORPATH, Anchor);
#else
    vim_free(Anchor);
#endif

    return matches;
}

    static int
sortcmp(const void *a, const void *b)
{
    char *s = *(char **)a;
    char *t = *(char **)b;

    return pathcmp(s, t, -1);
}

/*
 * Return TRUE if "p" has wildcards that can be expanded by mch_expandpath().
 */
    int
mch_has_exp_wildcard(char_u *p)
{
    for ( ; *p; MB_PTR_ADV(p))
    {
	if (*p == '\\' && p[1] != NUL)
	    ++p;
	else if (vim_strchr((char_u *)"*?[(#", *p) != NULL)
	    return TRUE;
    }
    return FALSE;
}

    int
mch_has_wildcard(char_u *p)
{
    for ( ; *p; MB_PTR_ADV(p))
    {
	if (*p == '\\' && p[1] != NUL)
	    ++p;
	else
	    if (vim_strchr((char_u *)"*?[(#$`", *p) != NULL
		    || (*p == '~' && p[1] != NUL))
		return TRUE;
    }
    return FALSE;
}

/*
 * Return TRUE if "name" is a valid console
 */
    int
mch_is_console(char_u *name)
{
#ifdef FEAT_GUI
    if(gui.in_use || gui.starting)
    {
	return FALSE;
    }
#endif

    if(STRCMP(name, "amiga") == 0)
    {
	return TRUE;
    }

    if(STRCMP(name, "morphos") == 0)
    {
	return TRUE;
    }

    return FALSE;
}

/*
 * With AmigaDOS 2.0 support for reading local environment variables
 *
 * Two buffers are allocated:
 * - A big one to do the expansion into.  It is freed before returning.
 * - A small one to hold the return value.  It is kept until the next call.
 */
    char_u *
mch_getenv(char_u *var)
{
    int		    len;
    UBYTE	    *buf;		// buffer to expand in
    char_u	    *retval;		// return value
    static char_u   *alloced = NULL;	// allocated memory

    VIM_CLEAR(alloced);
    retval = NULL;

    buf = alloc(IOSIZE);
    if (buf == NULL)
	return NULL;

    len = GetVar((UBYTE *)var, buf, (long)(IOSIZE - 1), (long)0);
    if (len >= 0)
    {
	retval = vim_strsave((char_u *)buf);
	alloced = retval;
    }

    vim_free(buf);

    // if $VIM is not defined, use "vim:" instead
    if (retval == NULL && STRCMP(var, "VIM") == 0)
	retval = (char_u *)"vim:";

    return retval;
}

/*
 * Amiga version of setenv() with AmigaDOS 2.0 support.
 */
// ARGSUSED
    int
mch_setenv(char *var, char *value, int x UNUSED)
{
    if (SetVar((UBYTE *)var, (UBYTE *)value, (LONG)-1, (ULONG)GVF_LOCAL_ONLY))
	return 0;   // success
    return -1;	    // failure
}

/*
 * Fill the buffer "buf" with "len" random bytes.
 * Return OK on success or FAIL if RANDOM: is unavailable.
 */
    int
mch_get_random(char_u *buf, int len)
{
    // Don't show requester if RANDOM: doesn't exist
    const void *req_handle = mch_disable_volume_requester();

    BPTR fh = Open("RANDOM:", MODE_OLDFILE);

    mch_enable_volume_requester(req_handle);

    int status;

    if (fh == (BPTR) NULL || Read(fh, buf, len) != len)
	status = FAIL;
    else
	status = OK;

    Close(fh);
    return status;
}

/*
 * Execute "argv" directly without the shell and return the output.
 * Used by system() and systemlist() when the command is a List.
 * "infile" is an optional temp file for stdin input.
 * "flags" is SHELL_SILENT etc.
 * When "ret_len" is not NULL, set it to the length of the output.
 * Returns the output in allocated memory (or NULL on error).
 * Sets v:shell_error to the exit status.
 */
    char_u *
mch_get_cmd_output_direct(
    char	**argv,
    char_u	*infile,
    int		flags UNUSED,
    int		*ret_len)
{
    garray_T ga;
    ga_init2(&ga, sizeof(char_u *), 4);

    // Merge strings into one command
    for (size_t i = 0; argv[i]; ++i)
    {
	ga_copy_string(&ga, (char_u *) argv[i] );
    }

    char_u *buf = NULL;
    char_u *cmd = ga_concat_strings(&ga, " ");

    ga_clear_strings(&ga);

    if (cmd)
    {
	// Use temp file instead of proc + pipe.
	char_u *tmp = vim_tempname('c', FALSE);

	if (tmp)
	{
	    BPTR output = Open(tmp, MODE_NEWFILE);

	    if (output)
	    {
		// Use input if required.
		BPTR input = infile ? Open(infile, MODE_OLDFILE) : (BPTR) NULL;

		SystemTags(cmd, SYS_Output, output, SYS_Input, input, TAG_DONE);

		if (input)
		    Close(input);

		// Get file size
		Seek(output, 0, OFFSET_END);
		LONG size = Seek(output, 0, OFFSET_BEGINNING);

		buf = alloc(size + 1);

		if (buf)
		{
		    buf[size] = NUL;

		    Read(output, buf, size);

		    if (ret_len)
			*ret_len = size;
		}

		Close(output);
		DeleteFile(tmp);
	    }
	    else
	    {
		semsg(_(e_cant_open_file_str), tmp);
	    }

	    vim_free(tmp);
	}

	vim_free(cmd);
    }

    return buf;
}

#if defined(__libnix__) && defined(__amigaos3__)
/*
 * libnix implements fgets() by calling getc() for every single character,
 * which is slow on 68k.  Every line of a sourced script is read with fgets(),
 * thus replace it with a version that copies directly from the stdio buffer.
 * Like the libnix version, a "size" of zero or less means no limit, gets()
 * depends on that.
 */
    __stdargs char *
fgets(char *s, int size, FILE *stream)
{
    char	*p = s;
    long	left = size > 0 ? size - 1 : LONG_MAX;

    while (left > 0)
    {
	unsigned char	*nl;
	long		n;

	if (stream->_r <= 0)
	{
	    // Buffer empty, refill it.  This returns the first character.
	    int c = __srget(stream);

	    if (c == EOF)
	    {
		if (p == s)
		    return NULL;
		break;
	    }
	    *p++ = c;
	    --left;
	    if (c == '\n')
		break;
	    continue;
	}

	n = stream->_r < left ? stream->_r : left;
	nl = memchr(stream->_p, '\n', n);
	if (nl != NULL)
	    n = nl - stream->_p + 1;
	mch_memmove(p, stream->_p, n);
	stream->_p += n;
	stream->_r -= n;
	p += n;
	left -= n;
	if (nl != NULL)
	    break;
    }
    *p = NUL;
    return s;
}
#endif

#if defined(__libnix__) && defined(__amigaos3__) && !defined(NO_SB_ALLOC)
/*
 * Memory allocator replacing the one of libnix.
 *
 * libnix gets memory in 16 Kbyte puddles and free() searches through the list
 * of all puddles to find the one a block belongs to, malloc() tries one puddle
 * after the other.  With a few Mbyte in use that is slow on 68k, and Vim
 * allocates and frees lots of small blocks.
 *
 * Here, small blocks are taken from 32 Kbyte chunks and are kept on a free
 * list for their size when freed, both malloc() and free() take constant time.
 * Small blocks are not returned to the system before exiting.  Big blocks are
 * allocated with AllocMem().  All memory is freed when exiting.
 */
# include <stabs.h>

# define SB_GRAIN	8		// granularity of small block sizes
# define SB_MAX		512		// maximum size of a small block
# define SB_CLASSES	(SB_MAX / SB_GRAIN)
# define SB_CHUNK	(32 * 1024)	// memory is taken in chunks this big
# define SB_BIG		0xffffffffUL	// size class of a big block

/*
 * Header of a chunk of small blocks and of a big block.  The size class
 * ("cls") is right before the memory returned to the caller, for small blocks
 * the header is only this.
 */
typedef struct
{
    struct MinNode	node;
    ULONG		size;	    // size of a big block as requested
    ULONG		cls;	    // SB_BIG
} sb_head_T;

static struct MinList sb_list = {
    (struct MinNode *)&sb_list.mlh_Tail, NULL,
    (struct MinNode *)&sb_list.mlh_Head
};
static void	*sb_free_list[SB_CLASSES];
static char	*sb_next = NULL;    // unused part of the newest chunk
static char	*sb_end = NULL;

/*
 * The allocator itself.  calloc() must not call malloc(): the compiler may
 * turn malloc() followed by clearing the memory into a call to calloc().
 */
    static void *
sb_alloc(size_t size)
{
    if (size <= SB_MAX - sizeof(ULONG))
    {
	ULONG	cls = size == 0 ? 0 : (size - 1 + sizeof(ULONG)) / SB_GRAIN;
	ULONG	len = (cls + 1) * SB_GRAIN;
	char	*p = sb_free_list[cls];

	if (p != NULL)
	{
	    sb_free_list[cls] = *(void **)p;
	    return p;
	}
	if (sb_end - sb_next < (long)len)
	{
	    sb_head_T *c = AllocMem(SB_CHUNK, MEMF_ANY);

	    if (c == NULL)
		return NULL;
	    c->size = SB_CHUNK;
	    c->cls = 0;
	    AddTail((struct List *)&sb_list, (struct Node *)c);
	    sb_next = (char *)(c + 1);
	    sb_end = (char *)c + SB_CHUNK;
	}
	p = sb_next;
	sb_next += len;
	*(ULONG *)p = cls;
	return p + sizeof(ULONG);
    }
    else
    {
	sb_head_T *h = AllocMem(size + sizeof(sb_head_T), MEMF_ANY);

	if (h == NULL)
	    return NULL;
	h->size = size;
	h->cls = SB_BIG;
	AddTail((struct List *)&sb_list, (struct Node *)h);
	return h + 1;
    }
}

    __stdargs void *
malloc(size_t size)
{
    return sb_alloc(size);
}

    __stdargs void
free(void *ptr)
{
    ULONG cls;

    if (ptr == NULL)
	return;
    cls = ((ULONG *)ptr)[-1];
    if (cls == SB_BIG)
    {
	sb_head_T *h = (sb_head_T *)ptr - 1;

	Remove((struct Node *)h);
	FreeMem(h, h->size + sizeof(sb_head_T));
    }
    else
    {
	*(void **)ptr = sb_free_list[cls];
	sb_free_list[cls] = ptr;
    }
}

    __stdargs void *
realloc(void *ptr, size_t size)
{
    size_t  old;
    void    *p;
    ULONG   cls;

    if (ptr == NULL)
	return malloc(size);
    cls = ((ULONG *)ptr)[-1];
    old = cls == SB_BIG ? ((sb_head_T *)ptr - 1)->size
				      : (cls + 1) * SB_GRAIN - sizeof(ULONG);
    if (size <= old && (cls != SB_BIG || size > old / 2))
	return ptr;
    p = malloc(size);
    if (p != NULL)
    {
	mch_memmove(p, ptr, size < old ? size : old);
	free(ptr);
    }
    return p;
}

    __stdargs void *
calloc(size_t nmemb, size_t size)
{
    void *p;

    if (size != 0 && nmemb > (size_t)-1 / size)
	return NULL;
    p = sb_alloc(nmemb * size);
    if (p != NULL)
	vim_memset(p, 0, nmemb * size);
    return p;
}

// Not static, ADD2EXIT() refers to it by name.
void sb_exit(void);
    void __attribute__((used))
sb_exit(void)
{
    struct MinNode *n;

    while ((n = (struct MinNode *)RemHead((struct List *)&sb_list)) != NULL)
	FreeMem(n, ((sb_head_T *)n)->cls == SB_BIG
		 ? ((sb_head_T *)n)->size + sizeof(sb_head_T) : SB_CHUNK);
}

// Run late, after everything that may still free memory, like libnix does.
ADD2EXIT(sb_exit, -50);
#endif
