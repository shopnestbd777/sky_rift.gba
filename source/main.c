#include <tonc.h>
#include <stdio.h>

// Tile indices in 4bpp CHR memory
#define TILE_EMPTY   0
#define TILE_FLOOR   1
#define TILE_EDGE    2
#define TILE_PLAYER  3
#define TILE_ENEMY   4
#define TILE_ORB     5

// Palette bank indices
#define PAL_BG       0
#define PAL_SPRITE   1

typedef enum {
    ELEM_FLAME = 0,
    ELEM_FROST = 1,
    ELEM_WIND  = 2
} Element;

typedef struct {
    const char* name;
    Element elem;
    COLOR color;
    int speed;
    int power;
} Character;

typedef struct {
    FIXED x, y;     // Fixed-point 24.8 position
    FIXED vx, vy;   // Velocity
    int hp;
    int active;
    int hit_timer;
    Element last_elem;
} Enemy;

static const Character PARTY[3] = {
    { "IGNIS", ELEM_FLAME, RGB15(31, 10,  4), 340, 2 },
    { "GLACI", ELEM_FROST, RGB15( 8, 24, 31), 280, 1 },
    { "ZEPHY", ELEM_WIND,  RGB15(12, 31, 18), 420, 1 }
};

#define MAX_ENEMIES 5

static Enemy enemies[MAX_ENEMIES];
static int active_char = 0;
static FIXED px = 120 << 8, py = 80 << 8;
static int dash_cd = 0;
static int atk_timer = 0;
static int score = 0;
static int wave = 1;
static int game_over = 0;

static void init_tiles_and_palettes(void) {
    // Background palette (bank 0): deep sky, stone floor, cliff edge
    pal_bg_mem[0] = RGB15( 4,  8, 16);
    pal_bg_mem[1] = RGB15(14, 15, 20);
    pal_bg_mem[2] = RGB15( 8,  9, 14);

    // Sprite palette (bank 1)
    pal_obj_bank[PAL_SPRITE][0] = RGB15(0, 0, 0);
    pal_obj_bank[PAL_SPRITE][1] = RGB15(31, 31, 31); // highlight
    pal_obj_bank[PAL_SPRITE][2] = PARTY[0].color;   // active hero tint
    pal_obj_bank[PAL_SPRITE][3] = RGB15(28,  6,  8); // enemy crimson
    pal_obj_bank[PAL_SPRITE][4] = RGB15(31, 26,  6); // elemental orb gold

    // Clear tile 0
    memset32(&tile_mem[0][TILE_EMPTY], 0, sizeof(TILE) / 4);

    // Tile 1: Sky-island stone floor
    for (int i = 0; i < 8; i++) {
        u32 row = 0x11111111;
        if (i == 0 || i == 7) row = 0x21111112;
        tile_mem[0][TILE_FLOOR].data[i] = row;
    }

    // Tile 2: Floating island rim
    for (int i = 0; i < 8; i++) {
        tile_mem[0][TILE_EDGE].data[i] = 0x22222222;
    }

    // Tile 3: 8x8 Hero sprite
    static const u32 hero_rows[8] = {
        0x00111100,
        0x01222210,
        0x01211210,
        0x00222200,
        0x01222210,
        0x00200200,
        0x00200200,
        0x00100100
    };
    memcpy32(tile_mem[4][TILE_PLAYER].data, hero_rows, 8);

    // Tile 4: 8x8 Coreling / Enemy sprite
    static const u32 enemy_rows[8] = {
        0x00333300,
        0x03333330,
        0x33133133,
        0x33333333,
        0x03333330,
        0x00300300,
        0x03000030,
        0x00000000
    };
    memcpy32(tile_mem[4][TILE_ENEMY].data, enemy_rows, 8);

    // Tile 5: 8x8 Elemental Pulse Orb
    static const u32 orb_rows[8] = {
        0x00044000,
        0x00411400,
        0x04144140,
        0x41444414,
        0x41444414,
        0x04144140,
        0x00411400,
        0x00044000
    };
    memcpy32(tile_mem[4][TILE_ORB].data, orb_rows, 8);
}

static void draw_arena_map(void) {
    SCR_ENTRY* map = se_mem[30];
    // Arena occupies rows 4..17, cols 4..25
    for (int ty = 0; ty < 20; ty++) {
        for (int tx = 0; tx < 30; tx++) {
            u16 entry = TILE_EMPTY;
            if (ty >= 4 && ty <= 17 && tx >= 4 && tx <= 25) {
                if (ty == 4 || ty == 17 || tx == 4 || tx == 25) {
                    entry = TILE_EDGE;
                } else {
                    entry = TILE_FLOOR;
                }
            }
            map[ty * 32 + tx] = entry;
        }
    }
}

static void spawn_wave(void) {
    int count = 2 + (wave / 2);
    if (count > MAX_ENEMIES) count = MAX_ENEMIES;

    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (i < count) {
            enemies[i].active = 1;
            enemies[i].hp = 2 + (wave / 3);
            enemies[i].hit_timer = 0;
            enemies[i].last_elem = (Element)-1;

            // Spawn near edges of floating island
            int side = (i + wave) & 3;
            if (side == 0) { enemies[i].x = 44 << 8;  enemies[i].y = (44 + i * 18) << 8; }
            if (side == 1) { enemies[i].x = 196 << 8; enemies[i].y = (44 + i * 18) << 8; }
            if (side == 2) { enemies[i].x = (48 + i * 28) << 8; enemies[i].y = 38 << 8; }
            if (side == 3) { enemies[i].x = (48 + i * 28) << 8; enemies[i].y = 130 << 8; }

            enemies[i].vx = 0;
            enemies[i].vy = 0;
        } else {
            enemies[i].active = 0;
        }
    }
}

static void swap_character(int next_idx) {
    if (next_idx == active_char) return;
    active_char = next_idx;
    pal_obj_bank[PAL_SPRITE][2] = PARTY[active_char].color;

    // Quick swap-in pulse that hits nearby enemies and triggers elemental reaction
    FIXED pulse_radius = 22 << 8;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (!enemies[i].active) continue;
        int dx = (enemies[i].x - px) >> 8;
        int dy = (enemies[i].y - py) >> 8;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx < (pulse_radius >> 8) && dy < (pulse_radius >> 8)) {
            int dmg = 1;
            if (enemies[i].last_elem != (Element)-1 &&
                enemies[i].last_elem != PARTY[active_char].elem) {
                // Elemental reaction bonus!
                dmg += 2;
                score += 25;
            }
            enemies[i].hp -= dmg;
            enemies[i].hit_timer = 10;
            enemies[i].last_elem = PARTY[active_char].elem;
            if (enemies[i].hp <= 0) {
                enemies[i].active = 0;
                score += 50;
            }
        }
    }
}

static void trigger_attack(void) {
    if (atk_timer > 0) return;
    atk_timer = 12;

    int reach = (PARTY[active_char].elem == ELEM_FROST) ? 26 : 18;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (!enemies[i].active) continue;
        int dx = (enemies[i].x - px) >> 8;
        int dy = (enemies[i].y - py) >> 8;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx <= reach && dy <= reach) {
            int dmg = PARTY[active_char].power;
            if (enemies[i].last_elem != (Element)-1 &&
                enemies[i].last_elem != PARTY[active_char].elem) {
                dmg += 2; // Swirl / Melt / Shatter burst
                score += 25;
            }
            enemies[i].hp -= dmg;
            enemies[i].hit_timer = 8;
            enemies[i].last_elem = PARTY[active_char].elem;
            if (enemies[i].hp <= 0) {
                enemies[i].active = 0;
                score += 50;
            }
        }
    }
}

static void reset_game(void) {
    active_char = 0;
    px = 120 << 8;
    py = 80 << 8;
    dash_cd = 0;
    atk_timer = 0;
    score = 0;
    wave = 1;
    game_over = 0;
    pal_obj_bank[PAL_SPRITE][2] = PARTY[active_char].color;
    spawn_wave();
}

int main(void) {
    irq_init(NULL);
    irq_add(II_VBLANK, NULL);

    // BG0: regular tiled map on screen block 30, char block 0
    REG_BG0CNT = BG_CBB(0) | BG_SBB(30) | BG_4BPP | BG_REG_32x32;
    REG_DISPCNT = DCNT_MODE0 | DCNT_BG0 | DCNT_OBJ | DCNT_OBJ_1D;

    init_tiles_and_palettes();
    draw_arena_map();
    oam_init(oam_mem, 128);
    reset_game();

    char hud_buf[32];

    while (1) {
        VBlankIntrWait();
        key_poll();

        if (game_over) {
            if (key_hit(KEY_START | KEY_A)) {
                reset_game();
            }
        } else {
            // Fast character swap: L / R cycles, SELECT swaps to 3rd member
            if (key_hit(KEY_L)) {
                swap_character((active_char + 2) % 3);
            }
            if (key_hit(KEY_R)) {
                swap_character((active_char + 1) % 3);
            }
            if (key_hit(KEY_SELECT)) {
                swap_character((active_char + 2) % 3);
            }

            // Movement
            int spd = PARTY[active_char].speed;
            if (dash_cd > 0) dash_cd--;
            if (atk_timer > 0) atk_timer--;

            if (key_hit(KEY_B) && dash_cd == 0) {
                spd = spd * 2 + 120;
                dash_cd = 24;
            }

            px += key_tri_horz() * spd;
            py += key_tri_vert() * spd;

            // Clamp inside floating island bounds (x: 40..192, y: 36..132)
            if (px < (40 << 8))  px = 40 << 8;
            if (px > (192 << 8)) px = 192 << 8;
            if (py < (36 << 8))  py = 36 << 8;
            if (py > (132 << 8)) py = 132 << 8;

            if (key_hit(KEY_A)) {
                trigger_attack();
            }

            // Update enemies
            int remaining = 0;
            for (int i = 0; i < MAX_ENEMIES; i++) {
                if (!enemies[i].active) continue;
                remaining++;
                if (enemies[i].hit_timer > 0) enemies[i].hit_timer--;

                FIXED dx = px - enemies[i].x;
                FIXED dy = py - enemies[i].y;
                FIXED espd = 90 + (wave * 8);
                if (espd > 210) espd = 210;

                if (dx > 0) enemies[i].x += espd;
                else if (dx < 0) enemies[i].x -= espd;

                if (dy > 0) enemies[i].y += espd;
                else if (dy < 0) enemies[i].y -= espd;

                // Check contact damage with hero
                int cdx = (enemies[i].x - px) >> 8;
                int cdy = (enemies[i].y - py) >> 8;
                if (cdx < 0) cdx = -cdx;
                if (cdy < 0) cdy = -cdy;
                if (cdx < 7 && cdy < 7 && dash_cd < 16) {
                    game_over = 1;
                }
            }

            if (remaining == 0) {
                wave++;
                score += 100;
                spawn_wave();
            }
        }

        // Render OAM sprites
        OBJ_ATTR* hero_obj = &oam_mem[0];
        obj_set_attr(hero_obj,
            ATTR0_SQUARE | ATTR0_4BPP,
            ATTR1_SIZE_8,
            ATTR2_PALBANK(PAL_SPRITE) | TILE_PLAYER);
        obj_set_pos(hero_obj, px >> 8, py >> 8);

        // Elemental attack orb indicator
        OBJ_ATTR* orb_obj = &oam_mem[1];
        if (atk_timer > 0) {
            int ox = (px >> 8) + (key_tri_horz() * 8);
            int oy = (py >> 8) + (key_tri_vert() * 8);
            obj_set_attr(orb_obj,
                ATTR0_SQUARE | ATTR0_4BPP,
                ATTR1_SIZE_8,
                ATTR2_PALBANK(PAL_SPRITE) | TILE_ORB);
            obj_set_pos(orb_obj, ox, oy);
        } else {
            obj_hide(orb_obj);
        }

        for (int i = 0; i < MAX_ENEMIES; i++) {
            OBJ_ATTR* eobj = &oam_mem[2 + i];
            if (enemies[i].active) {
                obj_set_attr(eobj,
                    ATTR0_SQUARE | ATTR0_4BPP,
                    ATTR1_SIZE_8,
                    ATTR2_PALBANK(PAL_SPRITE) | TILE_ENEMY);
                obj_set_pos(eobj, enemies[i].x >> 8, enemies[i].y >> 8);
            } else {
                obj_hide(eobj);
            }
        }

        // Debug/NO$GBA status string in memory for inspection
        if (game_over) {
            siprintf(hud_buf, "GAME OVER S:%d W:%d", score, wave);
        } else {
            siprintf(hud_buf, "[%s] S:%d W:%d", PARTY[active_char].name, score, wave);
        }
        (void)hud_buf;
    }

    return 0;
}
