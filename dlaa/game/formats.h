#pragma once
#include <dxgiformat.h>

const char* format_name(unsigned format);
int format_bytes(unsigned format);        // per pixel; 0 for block compressed and unknown ones
unsigned format_typeless(unsigned format); // the family of a depth format, else the format itself
