// Splits a transcript into captions of a readable size. No game code in here, so the stand-in
// test can run it.
#pragma once

#include <wchar.h>

#define CAPTION_MAX    120   // characters on screen at once
#define CAPTIONS_LIMIT 64

typedef struct {
    int start, len;     // into the transcript
    float from;         // share of the recording (0 to 1) at which it appears
} caption;

int captions_split(const wchar_t* text, int len, caption* out, int cap);
