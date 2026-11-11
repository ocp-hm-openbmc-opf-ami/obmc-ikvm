#pragma once
/*
 * backslash and Intlbackslash have same X11 keysym mapped in en-uk
 * keyboard layout.
 * So defining custom X11 keysym value for Intlbackslash key mapping.
 * @param[value] 0x100005c i.e: U+005C + 0x01000000(Reference: X11/keysymdef.h)
 */
#define XK_Intlbackslash 0x100005c

/* JIS "Ro" key, shifted (0x100005f = U+005F + 0x01000000). */
#define XK_Ro_underscore 0x100005f

/* JIS "Ro" key, unshifted (0x10004db = XK_kana_RO(0x4db) + 0x01000000; not
 * reusing XK_kana_RO itself -- absent from this build's sysroot keysym.h). */
#define XK_Ro_backslash 0x10004db

/* JIS Yen key, unshifted (0x1000a5 = U+00A5 + 0x01000000). */
#define XK_Yen_sign 0x1000a5

/* JIS Yen key, shifted (0x100007c = U+007C + 0x01000000). */
#define XK_Yen_bar 0x100007c
