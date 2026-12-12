/* popn_overlay -- In-Game Overlay Menu (Esc) for Pop'n Music Portable 2 Recomp.
 *
 * Provides:
 *   - Main Menu (Resume, Controls, Sync/Offset, Audio, Video, Extras, Quit)
 *   - Interactive Keyboard + Raw HID Arcade Key Config with live 9-button indicator
 *   - Separate Audio Offset (ms) and Visual Offset (ms) + Keysound Trim
 *   - Master Volume, WASAPI Buffer, Display Mode, VSync
 *   - Contextual Help Box (description + practical example) on mouse hover or focus
 *   - Automatic persistence to controls.cfg
 */
#ifndef POPN_OVERLAY_H
#define POPN_OVERLAY_H

#include "popn_input.h"

/* Initialize overlay, apply saved settings (volume/offsets/display), and register
 * psp_window_set_overlay + psp_window_set_overlay_gen + popn_input_set_overlay_hook. */
void popn_overlay_init(const char *controls_cfg_path);

/* Called from host.c main loop when Escape is pressed.
 * Opens the overlay, goes back from a submenu, or closes the overlay. */
void popn_overlay_on_escape(void);

/* Returns 1 while the overlay is visible. */
int  popn_overlay_is_open(void);

/* Returns 1 if the user requested a clean game reset (e.g. Reset option or Save Slot switch). */
int  popn_overlay_restart_requested(void);
void popn_overlay_request_restart(void);

/* Live Visual Offset in milliseconds (-150..+150) for the rhythm chart renderer. */
int      popn_overlay_get_visual_offset_ms(void);
uint32_t popn_overlay_apply_visual_offset(uint32_t song_ms);

/* Automated self-tests (--test-overlay). Returns 0 if all pass. */
int  popn_overlay_run_self_tests(void);

#endif
