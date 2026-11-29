#ifndef MIDP_PLATFORM_HOST_H
#define MIDP_PLATFORM_HOST_H

/* Host development defaults (Windows/Linux desktop testing) */
#ifndef MIDP_HOST_WINDOW_SCALE
#define MIDP_HOST_WINDOW_SCALE 2
#endif

/* Desktop keyboard -> PocketGo physical button defaults:
 * Arrows -> D-Pad
 * Z      -> A (FIRE / NUM5)
 * X      -> B (Soft2 / Back)
 * C      -> X
 * V      -> Y
 * A / S  -> L1 / R1 (* / #)
 * Q / W  -> L2 / R2
 * Enter  -> START (Soft1 / OK)
 * Esc    -> SELECT (Overlay; Esc+Enter = Quit)
 */
#ifdef _WIN32
#define MIDP_HOST_KEY_A      'Z'
#define MIDP_HOST_KEY_B      'X'
#define MIDP_HOST_KEY_X      'C'
#define MIDP_HOST_KEY_Y      'V'
#define MIDP_HOST_KEY_L1     'A'
#define MIDP_HOST_KEY_R1     'S'
#define MIDP_HOST_KEY_L2     'Q'
#define MIDP_HOST_KEY_R2     'W'
#endif

#endif /* MIDP_PLATFORM_HOST_H */
