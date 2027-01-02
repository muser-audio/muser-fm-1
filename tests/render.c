/* renders a list of events ("frame on key velocity", "frame off key 0", last "frame end 0 0") to raw f32 stereo */
#include <stdio.h>
#include <string.h>
#include "msynth.c"
#include "msfx.c"
#include PATCH_H

int main(void)
{
    static msynth s;
    static ms_room room_of_s;
    static msfx fx;
    static float buf[2 * 256];
    unsigned at = 0, frame, key;
    char what[8];
    float x;
    ms_open(&room_of_s, &s, 1);
    ms_init(&s, &PATCHES[0]);
    msfx_init(&fx, PATCHES[0].fx, PATCHES[0].n_fx);
    while (scanf("%u %7s %u %f", &frame, what, &key, &x) == 4) {
        while (at < frame) {
            unsigned n = frame - at < 256 ? frame - at : 256;
            ms_render(&room_of_s, buf, n);
            msfx_render(&fx, buf, n);
            fwrite(buf, 8, n, stdout);
            at += n;
        }
        if (!strcmp(what, "on"))
            ms_note_on(&s, (uint8_t)key, x);
        else if (!strcmp(what, "off"))
            ms_note_off(&s, (uint8_t)key);
    }
    return 0;
}
