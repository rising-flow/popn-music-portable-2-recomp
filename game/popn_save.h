/* popn_save -- Save Data manager (5 profile slots, Party Mode MapInit.arc
 * auto-population, and 100% Full Unlock) for Pop'n Music Portable 2 (ULJM05959). */

#ifndef POPN_SAVE_H
#define POPN_SAVE_H

#include <stddef.h>
#include <stdint.h>

#define POPN_SAVE_SLOTS          5
#define POPN_SAVE_SIZE           0x53F38u  /* 343,864 bytes */
#define POPN_SAVE_RAM_ADDR       0x00133C70u
#define POPN_SAVE_MAPS_OFF       0x00748u
#define POPN_SAVE_MAP_STRIDE     16392u    /* 0x4008 */
#define POPN_SAVE_UNLOCK_OFF     0x53E04u
#define POPN_SAVE_UNLOCK_LEN     300u      /* 0x53E04..0x53F2F (2,400 unlock bits) */

typedef struct {
    int  exists;
    int  is_active;
    int  is_full_unlock;
    int  has_party_maps;
    char player_name[32];
} popn_save_slot_info;

/* Initialize save manager with data root (e.g. "work/data") and active slot (1..5).
 * Automatically backs up an existing POP2DAT into the active slot file if needed,
 * and ensures its 6 Party Mode maps are populated from MSICON.pak. */
void popn_save_init(const char *data_root, int active_slot_1based);

/* Current active slot (1..5). */
int popn_save_get_active_slot(void);

/* Ensure buf (length POPN_SAVE_SIZE) has all 6 valid 'MP\0\0' Party Mode maps
 * at POPN_SAVE_MAPS_OFF by extracting MSICON.pak -> MapInit.arc if missing.
 * Returns 1 if maps were injected, 0 if already valid, -1 on error. */
int popn_save_ensure_party_maps(uint8_t *buf, size_t len, const char *data_root);

/* Called by hle_SavedataInitStart when the game writes POP2DAT:
 * ensures Party Mode maps are present and mirrors POP2DAT to POP2DAT_slot<active>. */
void popn_save_on_game_write(uint8_t *buf, size_t len);

/* Inspect metadata for a slot (1..5). Returns 0 on success. */
int popn_save_get_slot_info(int slot_1based, popn_save_slot_info *out);

/* Switch active slot to an existing slot (1..5), copy to POP2DAT, and hot-reload
 * into guest RAM if the runtime is active. Returns 0 on success, -1 on error. */
int popn_save_select_slot(int slot_1based);

/* Create a fresh valid POP2DAT in slot (1..5) with all 6 Party Mode maps.
 * If full_unlock != 0, unlocks 100% of songs, characters, costumes and items.
 * Also activates the newly created slot and hot-reloads guest RAM.
 * Returns 0 on success, -1 on error. */
int popn_save_create_slot(int slot_1based, int full_unlock);

/* Apply 100% Full Unlock to an existing slot (1..5). If it is the active slot,
 * also updates POP2DAT and guest RAM immediately. Returns 0 on success. */
int popn_save_apply_full_unlock(int slot_1based);

/* Delete a slot (1..5). If it is the active slot, also removes POP2DAT.
 * Returns 0 on success. */
int popn_save_delete_slot(int slot_1based);

/* Self-test suite for --test-overlay (uses a temporary directory, never touches real saves).
 * Returns number of failures (0 = all passed). */
int popn_save_run_self_tests(void);

#endif /* POPN_SAVE_H */
