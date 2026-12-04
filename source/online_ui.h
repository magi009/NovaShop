#ifndef NOVASHOP_ONLINE_UI_H
#define NOVASHOP_ONLINE_UI_H

#include <switch.h>

void online_menu(PadState *pad);
void online_import(PadState *pad, const char *url);
int nova_keyboard(char *out, size_t size, const char *header);

#endif
