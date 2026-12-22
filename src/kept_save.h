// The file side of the kept quick save (quicksave.c). No game code, so tests/standin.c tests it.
#pragma once

#define KEPT_NAME_MAX 128

// Slot of a checkpoint file name, "<checkpoint>-<slot>_<month>_<day>_<year>_<hour>_<minute>_
// <second>_<number>.sav". -1 when the name has another form.
int kept_slot(const char* file);

// 1 when the file is a whole checkpoint: its MD5, the marks at the start and the end.
int kept_check(const char* path);

// The kept save of a slot in dir. 1 found, 0 none, -1 the folder cannot be read.
int kept_find(const char* dir, int slot, char file[KEPT_NAME_MAX]);

// Copies from_dir\file to dir and then removes the slot's older kept save. The older one stays
// until the new copy is whole and on disk. NULL when done, else what went wrong.
const char* kept_store(const char* from_dir, const char* file, const char* dir);
