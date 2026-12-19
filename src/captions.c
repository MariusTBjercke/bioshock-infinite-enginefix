#include "captions.h"

static int is_space(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; }

static int is_closing(wchar_t c) { return c == L'"' || c == L'\'' || c == 0x201D || c == 0x2019 || c == L')' || c == L']'; }

// How good a place to end a caption after text[i] is: 3 sentence, 2 clause, 1 word, 0 no.
static int break_rank(const wchar_t* text, int len, int i)
{
    wchar_t c;
    if (i + 1 < len && !is_space(text[i + 1])) return 0;
    while (i > 0 && is_closing(text[i])) i--;
    c = text[i];
    if (c == L'.' || c == L'!' || c == L'?' || c == 0x2026) return 3;
    if (c == L',' || c == L';' || c == L':' || c == L'-' || c == 0x2013 || c == 0x2014) return 2;
    return 1;
}

int captions_split(const wchar_t* text, int len, caption* out, int cap)
{
    float total = 0, at = 0;
    int n = 0, pos = 0, i;
    while (n < cap) {
        int end, best = -1, rank = 0, rest;
        while (pos < len && is_space(text[pos])) pos++;
        if (pos >= len) break;
        rest = len - pos;
        if (rest <= CAPTION_MAX) end = len;
        else {
            // The last sentence end that fits, else the last clause, else the last word. The
            // first third is only used when nothing later will do: no captions of two words.
            for (i = 0; i < CAPTION_MAX; i++) {
                int r = break_rank(text, len, pos + i);
                if (i < CAPTION_MAX / 3 && r > 1) r = 1;
                if (r && r >= rank) { rank = r; best = i; }
            }
            end = best < 0 ? pos + CAPTION_MAX : pos + best + 1;
        }
        out[n].start = pos;
        while (end > pos && is_space(text[end - 1])) end--;
        out[n].len = end - pos;
        n++;
        pos = end;
    }
    // Speech takes time by length, plus a breath after each caption.
    for (i = 0; i < n; i++) total += (float)out[i].len + 8;
    for (i = 0; i < n; i++) {
        out[i].from = at / total;
        at += (float)out[i].len + 8;
    }
    return n;
}
