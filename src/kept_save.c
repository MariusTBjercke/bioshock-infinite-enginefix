// The file side of the kept quick save (docs/fixes/quick-save.md): one checkpoint file per slot in
// a folder of our own. Only reads the game's save folder.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kept_save.h"

#define FILE_LIMIT  (16u << 20)     // the game's are under 2 MB
#define MD5_SIZE    16              // the file starts with the MD5 of the rest
#define MARK_START  0xC24860DBu     // after the MD5
#define MARK_END    0xC12581B2u     // the last four bytes

typedef struct { int slot; unsigned long long when; int number; } name_parts;

static int parse(const char* file, name_parts* p)
{
    const char* dash = strchr(file, '-');
    int mon, day, year, hour, min, sec, used = 0;
    if (!dash || dash == file || strchr(dash + 1, '-') || strlen(file) >= KEPT_NAME_MAX || strpbrk(file, "\\/:")) return 0;
    if (sscanf_s(dash + 1, "%d_%d_%d_%d_%d_%d_%d_%d.sav%n", &p->slot, &mon, &day, &year, &hour, &min, &sec, &p->number, &used) != 8 ||
        !used || dash[1 + used] || p->slot < 0 || p->slot > 255) return 0;
    p->when = ((((year * 12ull + mon) * 31 + day) * 24 + hour) * 60 + min) * 60 + sec;
    return 1;
}

int kept_slot(const char* file)
{
    name_parts p;
    return parse(file, &p) ? p.slot : -1;
}

static int md5(const BYTE* data, DWORD size, BYTE out[MD5_SIZE])
{
    HCRYPTPROV prov;
    HCRYPTHASH hash;
    DWORD n = MD5_SIZE;
    int ok = 0;
    if (!CryptAcquireContextA(&prov, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) return 0;
    if (CryptCreateHash(prov, CALG_MD5, 0, 0, &hash)) {
        ok = CryptHashData(hash, data, size, 0) && CryptGetHashParam(hash, HP_HASHVAL, out, &n, 0);
        CryptDestroyHash(hash);
    }
    CryptReleaseContext(prov, 0);
    return ok;
}

// The content of a whole checkpoint file, NULL when it cannot be read or is damaged. Never stands
// in the way of the game: it may write or delete the file meanwhile.
static BYTE* read_checked(const char* path, DWORD* size)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    BYTE sum[MD5_SIZE], *data = NULL;
    DWORD got = 0;
    int ok = 0;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    *size = GetFileSize(f, NULL);
    if (*size >= MD5_SIZE + 8 && *size <= FILE_LIMIT && (data = (BYTE*)malloc(*size)) != NULL)
        ok = ReadFile(f, data, *size, &got, NULL) && got == *size &&
             *(DWORD*)(data + MD5_SIZE) == MARK_START && !memcmp(data + *size - 4, "\xB2\x81\x25\xC1", 4) &&
             md5(data + MD5_SIZE, *size - MD5_SIZE, sum) && !memcmp(sum, data, MD5_SIZE);
    CloseHandle(f);
    if (ok) return data;
    free(data);
    return NULL;
}

int kept_check(const char* path)
{
    DWORD size;
    BYTE* data = read_checked(path, &size);
    free(data);
    return data != NULL;
}

// Newest file of the slot, or with remove_but: deletes every file of the slot except that one.
static int walk(const char* dir, int slot, char* newest, const char* remove_but)
{
    char path[MAX_PATH];
    name_parts best = { 0 }, p;
    WIN32_FIND_DATAA fd;
    HANDLE f;
    DWORD err;
    int found = 0;
    if (_snprintf_s(path, sizeof path, _TRUNCATE, "%s\\*.sav", dir) < 0) return -1;
    f = FindFirstFileA(path, &fd);
    if (f == INVALID_HANDLE_VALUE) {
        err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND ? 0 : -1;
    }
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !parse(fd.cFileName, &p) || p.slot != slot) continue;
        if (remove_but) {
            if (_stricmp(fd.cFileName, remove_but) && _snprintf_s(path, sizeof path, _TRUNCATE, "%s\\%s", dir, fd.cFileName) > 0)
                DeleteFileA(path);
        } else if (!found || p.when > best.when || (p.when == best.when && p.number > best.number)) {
            best = p;
            strcpy_s(newest, KEPT_NAME_MAX, fd.cFileName);
        }
        found = 1;
    } while (FindNextFileA(f, &fd));
    FindClose(f);
    return found;
}

int kept_find(const char* dir, int slot, char file[KEPT_NAME_MAX])
{
    return walk(dir, slot, file, NULL);
}

const char* kept_store(const char* from_dir, const char* file, const char* dir)
{
    char from[MAX_PATH], tmp[MAX_PATH], to[MAX_PATH];
    DWORD size, wrote = 0;
    int slot = kept_slot(file), ok;
    BYTE* data;
    HANDLE f;
    if (slot < 0) return "unknown form of file name";
    if (_snprintf_s(from, sizeof from, _TRUNCATE, "%s\\%s", from_dir, file) < 0 ||
        _snprintf_s(tmp, sizeof tmp, _TRUNCATE, "%s\\new.tmp", dir) < 0 ||
        _snprintf_s(to, sizeof to, _TRUNCATE, "%s\\%s", dir, file) < 0) return "the path is too long";
    data = read_checked(from, &size);
    if (!data) return "the game's file is missing or not whole";
    f = CreateFileA(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    ok = f != INVALID_HANDLE_VALUE;
    if (ok) {
        ok = WriteFile(f, data, size, &wrote, NULL) && wrote == size && FlushFileBuffers(f);
        CloseHandle(f);
    }
    free(data);
    if (!ok || !kept_check(tmp) || !MoveFileExA(tmp, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileA(tmp);
        return "the copy could not be written";
    }
    walk(dir, slot, NULL, file);
    return NULL;
}
