// The size of the shadow maps of characters and things, when the scene is drawn small.
#pragma once

int shadow_size_install(void);        // only while the plugin is loaded
void shadow_size_frame(float grow);   // drawing thread, once a frame: full / small of the next views, or 1
