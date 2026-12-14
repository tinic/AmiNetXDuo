/* Shared AmigaDOS update-settings writer for NetPrefs and InstallSameFile.
 * The host test supplies the DOS calls to exercise failed writes and renames.
 * SPDX-License-Identifier: MIT */
#ifndef AMINETXDUO_UPDPREFS_FILE_H
#define AMINETXDUO_UPDPREFS_FILE_H

#include <string.h>
#include "updprefs.h"

/* Capture IoErr before closing a handle or removing a temporary file. */
static LONG upd_io_error(void)
{
    LONG err = IoErr();
    return err > 0 ? err : RETURN_ERROR;
}

static int upd_missing(LONG err)
{
    return err == ERROR_OBJECT_NOT_FOUND || err == ERROR_DIR_NOT_FOUND;
}

/* A missing file is normal. A file we cannot read must never be replaced.
 * Input has room for one extra byte to detect oversized files. */
static LONG upd_write_prefs(const char *path, const char *first, const char *second,
                             char *input, LONG limit, char *scratch, char *output,
                             unsigned long capacity)
{
    char tmp[256], backup[256];
    LONG len = 0, err = 0;
    unsigned long n;
    BPTR fh;
    int existed;

    if (strlen(path) + sizeof(".tmp") > sizeof(tmp))
        return ERROR_LINE_TOO_LONG;
    fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    existed = fh != 0;
    if (existed)
    {
        len = Read(fh, input, limit + 1);
        if (len < 0) err = upd_io_error();
        if (!Close(fh) && !err) err = upd_io_error();
        if (err) return err;
        if (len > limit) return ERROR_LINE_TOO_LONG;
    }
    else
    {
        err = upd_io_error();
        if (!upd_missing(err)) return err;
    }

    n = second ? upd_prefs_set2(input, len, first, second, scratch, output, capacity)
               : upd_prefs_set(input, len, first, output, capacity);
    if (!n) return ERROR_LINE_TOO_LONG;
    if (n == (unsigned long)len && !memcmp(input, output, n)) return 0;

    strcpy(tmp, path);
    strcat(tmp, ".tmp");
    strcpy(backup, path);
    strcat(backup, ".bak");
    /* A prior failed rollback may have left the only good copy here. */
    fh = Lock((CONST_STRPTR)backup, ACCESS_READ);
    if (fh)
    {
        UnLock(fh);
        return ERROR_OBJECT_EXISTS;
    }
    err = upd_io_error();
    if (!upd_missing(err)) return err;
    err = 0;

    fh = Open((CONST_STRPTR)tmp, MODE_NEWFILE);
    if (!fh)
    {
        /* Only a new installation may need the AmiNetXDuo drawer.
         * Keep its creation inside this nonfatal operation too. */
        const char *part;
        BPTR lock;

        err = upd_io_error();
        if (existed || !upd_missing(err)) return err;
        part = (const char *)PathPart((CONST_STRPTR)path);
        if (!part || *part != '/') return err;
        tmp[part - path] = '\0';
        lock = CreateDir((CONST_STRPTR)tmp);
        if (!lock) return upd_io_error();
        UnLock(lock);
        tmp[part - path] = '/';
        fh = Open((CONST_STRPTR)tmp, MODE_NEWFILE);
        if (!fh) return upd_io_error();
        err = 0;
    }
    if (Write(fh, output, (LONG)n) != (LONG)n) err = upd_io_error();
    if (!Close(fh) && !err) err = upd_io_error();
    if (!err && existed && !Rename((CONST_STRPTR)path, (CONST_STRPTR)backup))
        err = upd_io_error();
    if (!err && !Rename((CONST_STRPTR)tmp, (CONST_STRPTR)path))
    {
        err = upd_io_error();
        if (existed && !Rename((CONST_STRPTR)backup, (CONST_STRPTR)path))
            err = upd_io_error(); /* leave .bak intact for recovery */
    }
    if (err)
        (VOID)DeleteFile((CONST_STRPTR)tmp);
    else if (existed)
        (VOID)DeleteFile((CONST_STRPTR)backup);
    return err;
}

#endif
