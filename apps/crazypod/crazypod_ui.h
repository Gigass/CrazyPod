#ifndef CRAZYPOD_UI_H
#define CRAZYPOD_UI_H

void crazypod_ui_usb_prompt_init(void);
/* Platform init keeps its boot cpu_boost() held; call this before
 * creating the UI thread so the UI owns (and later releases) it. */
void crazypod_ui_adopt_boot_cpu_boost(void);
void crazypod_ui_run(void) NORETURN_ATTR;

#endif
