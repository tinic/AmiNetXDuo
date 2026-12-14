/* Exercise the actual SETKEY / NetPrefs replacement code against a small
 * AmigaDOS model. No target files or mounted assigns are involved.
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>

typedef long LONG;
typedef int BPTR;
typedef void VOID;
typedef const char *CONST_STRPTR;
enum {
    MODE_OLDFILE = 1, MODE_NEWFILE, ACCESS_READ, RETURN_ERROR = 10,
    ERROR_OBJECT_IN_USE = 202, ERROR_OBJECT_EXISTS, ERROR_DIR_NOT_FOUND,
    ERROR_OBJECT_NOT_FOUND = 205, ERROR_LINE_TOO_LONG = 120, DISK_FULL = 221
};
enum { NORMAL, LOCKED, BUSY_RENAME, FULL, CLOSE_FAIL, ACTIVATE_FAIL,
       ROLLBACK_FAIL, CANNOT_CREATE, READ_FAIL };
static struct {
    char live[256], staged[256], backup[256];
    int drawer, fault, writes, error;
} fs;
static const char test_path[] = "ENVARC:AmiNetXDuo/Update";
static const char rc7[] = "; rc7\nAUTO=ON\nCHANNEL=PRERELEASE\nMIRROR=local\n";

static int fail(int code) { fs.error = code; return 0; }
static LONG IoErr(void) { return fs.error; }
static const char *PathPart(const char *s) { return strrchr(s, '/'); }
static int CreateDir(const char *dir)
{
    if (fs.fault == CANNOT_CREATE || strcmp(dir, "ENVARC:AmiNetXDuo"))
        return fail(ERROR_OBJECT_IN_USE);
    return fs.drawer = 1;
}
static int Lock(const char *s, int mode)
{
    (void)s;
    (void)mode;
    return fs.backup[0] ? 1 : fail(ERROR_OBJECT_NOT_FOUND);
}
static void UnLock(int lock) { (void)lock; }
static int Open(const char *s, int mode)
{
    if (!fs.drawer) return fail(ERROR_DIR_NOT_FOUND);
    if (mode == MODE_OLDFILE)
    {
        if (fs.fault == LOCKED) return fail(ERROR_OBJECT_IN_USE);
        return fs.live[0] ? 1 : fail(ERROR_OBJECT_NOT_FOUND);
    }
    if (!strstr(s, ".tmp")) return fail(ERROR_OBJECT_IN_USE);
    fs.writes++;
    return 2;
}
static LONG Read(int fh, char *out, LONG len)
{
    LONG n = (LONG)strlen(fs.live);
    (void)fh;
    if (fs.fault == READ_FAIL)
    {
        fail(ERROR_OBJECT_IN_USE);
        return -1;
    }
    if (len < n) n = len;
    memcpy(out, fs.live, n);
    return n;
}
static LONG Write(int fh, const char *data, LONG n)
{
    (void)fh;
    if (fs.fault == FULL || n >= (LONG)sizeof(fs.staged)) return fail(DISK_FULL);
    memcpy(fs.staged, data, n);
    fs.staged[n] = 0;
    return n;
}
static int Close(int fh)
{
    fs.error = 0;
    return fh == 2 && fs.fault == CLOSE_FAIL ? fail(DISK_FULL) : 1;
}
static char *slot(const char *name)
{
    return strstr(name, ".bak") ? fs.backup : strstr(name, ".tmp") ? fs.staged : fs.live;
}
static int Rename(const char *from, const char *to)
{
    char *src = slot(from), *dst = slot(to);
    if (src == fs.live && fs.fault == BUSY_RENAME) return fail(ERROR_OBJECT_IN_USE);
    if (dst == fs.live && (fs.fault == ROLLBACK_FAIL ||
        (src == fs.staged && fs.fault == ACTIVATE_FAIL))) return fail(DISK_FULL);
    if (*dst || !*src) return fail(ERROR_OBJECT_EXISTS);
    strcpy(dst, src);
    *src = 0;
    return 1;
}
static int DeleteFile(const char *s)
{
    *slot(s) = 0;
    fs.error = 0;
    return 1;
}

#include "updprefs_file.h"

static LONG save(const char *channel)
{
    char input[128], scratch[128], output[128];

    return upd_write_prefs(test_path, "AUTO=OFF", channel, input, sizeof(input) - 1,
                           channel ? scratch : NULL, output, sizeof(output));
}

#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "updprefs_file:%d: %s\n", \
                                          __LINE__, #x); return 1; } } while (0)

int test_updprefs_file(void)
{
    int fault;

    memset(&fs, 0, sizeof(fs));
    fs.fault = CANNOT_CREATE;
    REQUIRE(save(NULL) == ERROR_OBJECT_IN_USE);
    fs.fault = NORMAL;
    REQUIRE(save(NULL) == 0 && !strcmp(fs.live, "AUTO=OFF\n"));
    REQUIRE(save(NULL) == 0 && fs.writes == 1);

    memset(fs.live, 'x', 128);
    fs.live[128] = 0;
    REQUIRE(save(NULL) == ERROR_LINE_TOO_LONG && fs.writes == 1);
    strcpy(fs.live, rc7);
    fs.fault = READ_FAIL;
    REQUIRE(save(NULL) == ERROR_OBJECT_IN_USE && fs.writes == 1);
    for (fault = LOCKED; fault <= ACTIVATE_FAIL; fault++)
    {
        fs.fault = fault;
        REQUIRE(save(NULL) == (fault <= BUSY_RENAME ? ERROR_OBJECT_IN_USE : DISK_FULL));
        REQUIRE(!strcmp(fs.live, rc7) && !fs.staged[0] && !fs.backup[0]);
    }
    fs.fault = NORMAL;
    REQUIRE(save(NULL) == 0);
    REQUIRE(!strcmp(fs.live, "; rc7\nAUTO=OFF\nCHANNEL=PRERELEASE\nMIRROR=local\n"));
    REQUIRE(save("CHANNEL=RELEASE") == 0);
    REQUIRE(!strcmp(fs.live, "; rc7\nAUTO=OFF\nCHANNEL=RELEASE\nMIRROR=local\n"));
    REQUIRE(!fs.staged[0] && !fs.backup[0]);

    strcpy(fs.live, rc7);
    fs.fault = ROLLBACK_FAIL;
    REQUIRE(save(NULL) == DISK_FULL);
    REQUIRE(!strcmp(fs.backup, rc7) && !fs.live[0] && !fs.staged[0]);
    fs.fault = NORMAL;
    REQUIRE(save(NULL) == ERROR_OBJECT_EXISTS && !strcmp(fs.backup, rc7));
    return 0;
}
