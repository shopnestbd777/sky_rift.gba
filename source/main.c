#include <stdint.h>

#define REG_DISPCNT   (*(volatile uint16_t*)0x04000000)
#define REG_DISPSTAT  (*(volatile uint16_t*)0x04000004)
#define REG_VCOUNT    (*(volatile uint16_t*)0x04000006)
#define REG_BG0CNT    (*(volatile uint16_t*)0x04000008)
#define REG_KEYINPUT  (*(volatile uint16_t*)0x04000130)

#define PAL_BG_MEM    ((volatile uint16_t*)0x05000000)
#define PAL_OBJ_MEM   ((volatile uint16_t*)0x05000200)
#define VRAM_BASE     ((volatile uint16_t*)0x06000000)
#define OBJ_VRAM_BASE ((volatile uint16_t*)0x06010000)
#define OAM_MEM       ((volatile uint16_t*)0x07000000)

#define DCNT_MODE0    0x0000
#define DCNT_BG0      0x0100
#define DCNT_OBJ      0x1000
#define DCNT_OBJ_1D   0x0040

#define KEY_A         (1 << 0)
#define KEY_B         (1 << 1)
#define KEY_SELECT    (1 << 2)
#define KEY_START     (1 << 3)
#define KEY_RIGHT     (1 << 4)
#define KEY_LEFT      (1 << 5)
#define KEY_UP        (1 << 6)
#define KEY_DOWN      (1 << 7)
#define KEY_R         (1 << 8)
#define KEY_L         (1 << 9)
#define KEY_MASK      0x03FF

#define RGB15(r, g, b) ((uint16_t)(((r) & 31) | (((g) & 31) << 5) | (((b) & 31) << 10)))

typedef enum {
    ELEM_FLAME = 0,
    ELEM_FROST = 1,
    ELEM_WIND  = 2
} Element;

typedef struct {
    Element elem;
    uint16_t color;
    int speed;
    int power;
} Character;

typedef struct {
    int x, y; // 24.8 fixed point
    int hp;
    int active;
    Element last_elem;
} Enemy;

static const Character PARTY[3] = {
    { ELEM_FLAME, RGB15(31, 10,  4), 340, 2 },
    { ELEM_FROST, RGB15( 8, 24, 31), 280, 1 },
    { ELEM_WIND,  RGB15(12, 31, 18), 420, 1 }
};

#define MAX_ENEMIES 5

static Enemy enemies[MAX_ENEMIES];
static int active_char = 0;
static int px = 120 << 8, py = 80 << 8;
static int dash_cd = 0;
static int atk_timer = 0;
static int score = 0;
static int wave = 1;
static int game_over = 0;
static uint16_t key_curr = 0x03FF, key_prev = 0x03FF;

static void vsync(void) {
    while (REG_VCOUNT >= 160) {}
    while (REG_VCOUNT < 160) {}
}

static void key_poll(void) {
    key_prev = key_curr;
    key_curr = REG_KEYINPUT & KEY_MASK;
}

static int key_hit(uint16_t mask) {
    return (~key_curr & key_prev & mask) != 0;
}

static int key_down(uint16_t mask) {
    return (~key_curr & mask) != 0;
}

static void write_tile4(volatile uint16_t* dst_tile, const uint32_t rows[8]) {
    volatile uint32_t* dst32 = (volatile uint32_t*)dst_tile;
    for (int i = 0; i < 8; i++) {
        dst32[i] = rows[i];
    }
}

static void init_graphics(void) {
    // BG palette (bank 0)
    PAL_BG_MEM[0] = RGB15( 4,  8, 16);
    PAL_BG_MEM[1] = RGB15(14, 15, 20);
    PAL_BG_MEM[2] = RGB15( 8,  9, 14);

    // OBJ palette (bank 1 -> index 16..31)
    PAL_OBJ_MEM[16 + 0] = RGB15( 0,  0,  0);
    PAL_OBJ_MEM[16 + 1] = RGB15(31, 31, 31);
    PAL_OBJ_MEM[16 + 2] = PARTY[0].color;
    PAL_OBJ_MEM[16 + 3] = RGB15(28,  6,  8);
    PAL_OBJ_MEM[16 + 4] = RGB15(31, 26,  6);

    // Clear char block 0 (first 64 BG tiles)
    for (int i = 0; i < (64 * 16); i++) {
        VRAM_BASE[i] = 0;
    }

    // Tile 1: Sky-island floor
    static const uint32_t floor_rows[8] = {
        0x21111112, 0x11111111, 0x11111111, 0x11111111,
        0x11111111, 0x11111111, 0x11111111, 0x21111112
    };
    write_tile4(&VRAM_BASE[1 * 16], floor_rows);

    // Tile 2: Floating island rim
    static const uint32_t edge_rows[8] = {
        0x22222222, 0x22222222, 0x22222222, 0x22222222,
        0x22222222, 0x22222222, 0x22222222, 0x22222222
    };
    write_tile4(&VRAM_BASE[2 * 16], edge_rows);

    // Clear first 300 OBJ tiles in OBJ VRAM (0x06010000)
    for (int i = 0; i < (300 * 16); i++) {
        OBJ_VRAM_BASE[i] = 0;
    }

    // OBJ Tile 256: Hero
    static const uint32_t hero_rows[8] = {
        0x00111100, 0x01222210, 0x01211210, 0x00222200,
        0x01222210, 0x00200200, 0x00200200, 0x00100100
    };
    write_tile4(&OBJ_VRAM_BASE[256 * 16], hero_rows);

    // OBJ Tile 257: Enemy
    static const uint32_t enemy_rows[8] = {
        0x00333300, 0x03333330, 0x33133133, 0x33333333,
        0x03333330, 0x00300300, 0x03000030, 0x00000000
    };
    write_tile4(&OBJ_VRAM_BASE[257 * 16], enemy_rows);

    // OBJ Tile 258: Elemental orb
    static const uint32_t orb_rows[8] = {
        0x00044000, 0x00411400, 0x04144140, 0x41444414,
        0x41444414, 0x04144140, 0x00411400, 0x00044000
    };
    write_tile4(&OBJ_VRAM_BASE[258 * 16], orb_rows);

    // Screen block 30 (offset 30 * 1024 uint16s)
    volatile uint16_t* map = &VRAM_BASE[30 * 1024];
    for (int i = 0; i < 1024; i++) {
        map[i] = 0;
    }
    for (int ty = 4; ty <= 17; ty++) {
        for (int tx = 4; tx <= 25; tx++) {
            uint16_t tile = (ty == 4 || ty == 17 || tx == 4 || tx == 25) ? 2 : 1;
            map[ty * 32 + tx] = tile;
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
            enemies[i].last_elem = (Element)-1;
            int side = (i + wave) & 3;
            if (side == 0) { enemies[i].x = 44 << 8;  enemies[i].y = (44 + i * 18) << 8; }
            if (side == 1) { enemies[i].x = 196 << 8; enemies[i].y = (44 + i * 18) << 8; }
            if (side == 2) { enemies[i].x = (48 + i * 28) << 8; enemies[i].y = 38 << 8; }
            if (side == 3) { enemies[i].x = (48 + i * 28) << 8; enemies[i].y = 130 << 8; }
        } else {
            enemies[i].active = 0;
        }
    }
}

static void swap_character(int next_idx) {
    if (next_idx == active_char) return;
    active_char = next_idx;
    PAL_OBJ_MEM[16 + 2] = PARTY[active_char].color;

    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (!enemies[i].active) continue;
        int dx = (enemies[i].x - px) >> 8;
        int dy = (enemies[i].y - py) >> 8;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx < 22 && dy < 22) {
            int dmg = 1;
            if ((int)enemies[i].last_elem != -1 && enemies[i].last_elem != PARTY[active_char].elem) {
                dmg += 2;
                score += 25;
            }
            enemies[i].hp -= dmg;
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
            if ((int)enemies[i].last_elem != -1 && enemies[i].last_elem != PARTY[active_char].elem) {
                dmg += 2;
                score += 25;
            }
            enemies[i].hp -= dmg;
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
    PAL_OBJ_MEM[16 + 2] = PARTY[active_char].color;
    spawn_wave();
}

static void set_obj(int idx, uint16_t attr0, uint16_t attr1, uint16_t attr2) {
    volatile uint16_t* oam = &OAM_MEM[idx * 4];
    oam[0] = attr0;
    oam[1] = attr1;
    oam[2] = attr2;
}

static void hide_obj(int idx) {
    OAM_MEM[idx * 4 + 0] = 0x0200; // Y = 0, OBJ disable bit
}

int main(void) {
    REG_BG0CNT = (30 << 8); // SBB 30, CBB 0, 4bpp
    REG_DISPCNT = DCNT_MODE0 | DCNT_BG0 | DCNT_OBJ | DCNT_OBJ_1D;

    init_graphics();
    for (int i = 0; i < 128; i++) hide_obj(i);
    reset_game();

    while (1) {
        vsync();
        key_poll();

        int hx = 0, vy = 0;
        if (key_down(KEY_LEFT))  hx -= 1;
        if (key_down(KEY_RIGHT)) hx += 1;
        if (key_down(KEY_UP))    vy -= 1;
        if (key_down(KEY_DOWN))  vy += 1;

        if (game_over) {
            if (key_hit(KEY_START | KEY_A)) {
                reset_game();
            }
        } else {
            if (key_hit(KEY_L))      swap_character((active_char + 2) % 3);
            if (key_hit(KEY_R))      swap_character((active_char + 1) % 3);
            if (key_hit(KEY_SELECT)) swap_character((active_char + 2) % 3);

            int spd = PARTY[active_char].speed;
            if (dash_cd > 0) dash_cd--;
            if (atk_timer > 0) atk_timer--;

            if (key_hit(KEY_B) && dash_cd == 0) {
                spd = spd * 2 + 120;
                dash_cd = 24;
            }

            px += hx * spd;
            py += vy * spd;

            if (px < (40 << 8))  px = 40 << 8;
            if (px > (192 << 8)) px = 192 << 8;
            if (py < (36 << 8))  py = 36 << 8;
            if (py > (132 << 8)) py = 132 << 8;

            if (key_hit(KEY_A)) trigger_attack();

            int remaining = 0;
            for (int i = 0; i < MAX_ENEMIES; i++) {
                if (!enemies[i].active) continue;
                remaining++;

                int espd = 90 + (wave * 8);
                if (espd > 210) espd = 210;

                if (px > enemies[i].x) enemies[i].x += espd;
                else if (px < enemies[i].x) enemies[i].x -= espd;

                if (py > enemies[i].y) enemies[i].y += espd;
                else if (py < enemies[i].y) enemies[i].y -= espd;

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

        // Hero sprite (bank 1 -> palette 1 in attr2 bits 12..15)
        uint16_t hero_y = (uint16_t)((py >> 8) & 0xFF);
        uint16_t hero_x = (uint16_t)((px >> 8) & 0x1FF);
        set_obj(0, hero_y, hero_x, (1 << 12) | 256);

        if (atk_timer > 0) {
            uint16_t oy = (uint16_t)(((py >> 8) + vy * 8) & 0xFF);
            uint16_t ox = (uint16_t)(((px >> 8) + hx * 8) & 0x1FF);
            set_obj(1, oy, ox, (1 << 12) | 258);
        } else {
            hide_obj(1);
        }

        for (int i = 0; i < MAX_ENEMIES; i++) {
            if (enemies[i].active) {
                uint16_t ey = (uint16_t)((enemies[i].y >> 8) & 0xFF);
                uint16_t ex = (uint16_t)((enemies[i].x >> 8) & 0x1FF);
                set_obj(2 + i, ey, ex, (1 << 12) | 257);
            } else {
                hide_obj(2 + i);
            }
        }
    }
    return 0;
}
