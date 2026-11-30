// The polls the CoreS3 steps through with its Next poll button. Edit these before flashing:
// a question and 2 to 4 answers each. Anyone with the code on the screen can also start a
// one-off poll from a phone, at 192.168.4.1/admin.
#pragma once

struct DefaultPoll { const char *question; const char *answers[4]; };

static const DefaultPoll DEFAULT_POLLS[] = {
    {"How's it going so far?", {"Great", "OK", "Not for me"}},
    {"Used a microcontroller before?", {"Never", "A little", "Lots"}},
    {"Coffee or tea?", {"Coffee", "Tea", "Neither"}},
    {"How much do you know about AI on small devices?", {"Nothing yet", "A bit", "A lot"}},
};
