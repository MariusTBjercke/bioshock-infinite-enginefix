// What the game decides from a thing's size in pixels, when the scene is drawn small.
#pragma once

void pixel_size_install(void);       // only while the plugin is loaded
void pixel_size_frame(float grow);   // drawing thread, once a frame: full / small of the next views, or 1
