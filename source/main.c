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
    ELEM_NONE  = -1,
    ELEM_FLAME = 0,
    ELEM_FROST = 1,
    ELEM_WIND  = 2
} Element;

typedef struct {
    const char* tag;
    Element elem;
    uint16_t color;
    int speed;
    int power;
} Character;

typedef struct {
    int x, y; // 24.8 fixed point
    int hp;
    int active;
    int hit_timer;
    int react_timer;
    Element last_elem;
} Enemy;

static const Character PARTY[3] = {
    { "FLM", ELEM_FLAME, RGB15(31, 10,  4), 340, 2 },
    { "FRS", ELEM_FROST, RGB15( 8, 24, 31), 280, 1 },
    { "WND", ELEM_WIND,  RGB15(12, 31, 18), 420, 1 }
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

static void write_glyph_1bpp(int tile_idx, const uint8_t glyph[8], uint8_t fg, uint8_t bg) {
    uint32_t rows[8];
    for (int y = 0; y < 8; y++) {
        uint32_t r = 0;
        uint8_t bits = glyph[y];
        for (int x = 0; x < 8; x++) {
            uint8_t px_col = (bits & (1 << (7 - x))) ? fg : bg;
            r |= ((uint32_t)px_col) << (x * 4);
        }
        rows[y] = r;
    }
    write_tile4(&VRAM_BASE[tile_idx * 16], rows);
}

static const uint8_t* get_glyph(char c) {
    static const uint8_t g_space[8] = {0,0,0,0,0,0,0,0};
    static const uint8_t g_dash[8]  = {0,0,0,0x7E,0,0,0,0};
    static const uint8_t g_colon[8] = {0,0x18,0x18,0,0x18,0x18,0,0};
    static const uint8_t g_0[8] = {0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0};
    static const uint8_t g_1[8] = {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0};
    static const uint8_t g_2[8] = {0x3C,0x66,0x06,0x1C,0x30,0x60,0x7E,0};
    static const uint8_t g_3[8] = {0x7E,0x0C,0x18,0x1C,0x06,0x66,0x3C,0};
    static const uint8_t g_4[8] = {0x0C,0x1C,0x3C,0x6C,0x7E,0x0C,0x0C,0};
    static const uint8_t g_5[8] = {0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0};
    static const uint8_t g_6[8] = {0x1C,0x30,0x60,0x7C,0x66,0x66,0x3C,0};
    static const uint8_t g_7[8] = {0x7E,0x66,0x06,0x0C,0x18,0x18,0x18,0};
    static const uint8_t g_8[8] = {0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0};
    static const uint8_t g_9[8] = {0x3C,0x66,0x66,0x3E,0x06,0x0C,0x38,0};
    static const uint8_t g_A[8] = {0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0};
    static const uint8_t g_D[8] = {0x78,0x6C,0x66,0x66,0x66,0x6C,0x78,0};
    static const uint8_t g_E[8] = {0x7E,0x60,0x60,0x7C,0x60,0x60,0x7E,0};
    static const uint8_t g_F[8] = {0x7E,0x60,0x60,0x7C,0x60,0x60,0x60,0};
    static const uint8_t g_G[8] = {0x3C,0x66,0x60,0x6E,0x66,0x66,0x3E,0};
    static const uint8_t g_L[8] = {0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0};
    static const uint8_t g_M[8] = {0x63,0x77,0x7F,0x6B,0x63,0x63,0x63,0};
    static const uint8_t g_N[8] = {0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0};
    static const uint8_t g_O[8] = {0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0};
    static const uint8_t g_P[8] = {0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0};
    static const uint8_t g_R[8] = {0x7C,0x66,0x66,0x7C,0x6C,0x66,0x66,0};
    static const uint8_t g_S[8] = {0x3C,0x66,0x60,0x3C,0x06,0x66,0x3C,0};
    static const uint8_t g_T[8] = {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0};
    static const uint8_t g_V[8] = {0x66,0x66,0x66,0x66,0x66,0x3C,0x18,0};
    static const uint8_t g_W[8] = {0x63,0x63,0x63,0x6B,0x7F,0x77,0x63,0};

    switch (c) {
        case '-': return g_dash;
        case ':': return g_colon;
        case '0': return g_0; case '1': return g_1; case '2': return g_2;
        case '3': return g_3; case '4': return g_4; case '5': return g_5;
        case '6': return g_6; case '7': return g_7; case '8': return g_8;
        case '9': return g_9;
        case 'A': return g_A; case 'D': return g_D; case 'E': return g_E;
        case 'F': return g_F; case 'G': return g_G; case 'L': return g_L;
        case 'M': return g_M; case 'N': return g_N; case 'O': return g_O;
        case 'P': return g_P; case 'R': return g_R; case 'S': return g_S;
        case 'T': return g_T; case 'V': return g_V; case 'W': return g_W;
        default:  return g_space;
    }
}

static void init_hud_font(void) {
    PAL_BG_MEM[3] = RGB15(31, 31, 31);
    for (int c = 32; c < 128; c++) {
        write_glyph_1bpp(c, get_glyph((char)c), 3, 0);
    }
}

static void draw_text(int tx, int ty, const char* s) {
    volatile uint16_t* map = &VRAM_BASE[30 * 1024];
    int x = tx;
    for (int i = 0; s[i] != '\0' && x < 30; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (ch < 32 || ch >= 128) ch = ' ';
        map[ty * 32 + x] = (uint16_t)ch;
        x++;
    }
}

static void clear_hud_rows(void) {
    volatile uint16_t* map = &VRAM_BASE[30 * 1024];
    for (int x = 0; x < 30; x++) {
        map[1 * 32 + x]  = 0;
        map[18 * 32 + x] = 0;
    }
}

static void update_hud(void) {
    clear_hud_rows();

    char line[30];
    int idx = 0;
    const char* tag = PARTY[active_char].tag;
    for (int i = 0; tag[i] && idx < 28; i++) line[idx++] = tag[i];
    line[idx++] = ' ';
    line[idx++] = 'S';
    line[idx++] = ':';

    int s = score;
    char sbuf[6];
    int sp = 0;
    if (s == 0) {
        sbuf[sp++] = '0';
    } else {
        char rev[6];
        int rp = 0;
        while (s > 0 && rp < 5) {
            rev[rp++] = (char)('0' + (s % 10));
            s /= 10;
        }
        while (rp > 0) sbuf[sp++] = rev[--rp];
    }
    for (int i = 0; i < sp && idx < 28; i++) line[idx++] = sbuf[i];

    line[idx++] = ' ';
    line[idx++] = 'W';
    line[idx++] = ':';
    int w = wave;
    if (w >= 10) line[idx++] = (char)('0' + ((w / 10) % 10));
    line[idx++] = (char)('0' + (w % 10));
    line[idx] = '\0';

    draw_text(4, 1, line);

    if (game_over) {
        draw_text(4, 18, "GAME OVER - PRESS START");
    }
}

static void sync_enemy_palette(void) {
    int any_react = 0;
    int any_hit = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (!enemies[i].active) continue;
        if (enemies[i].react_timer > 0) any_react = 1;
        else if (enemies[i].hit_timer > 0) any_hit = 1;
    }

    if (any_react) {
        PAL_OBJ_MEM[16 + 3] = RGB15(31, 28,  8);
    } else if (any_hit) {
        PAL_OBJ_MEM[16 + 3] = RGB15(31, 31, 31);
    } else {
        PAL_OBJ_MEM[16 + 3] = RGB15(28,  6,  8);
    }
}

static uint16_t get_element_pip_tile(Element elem) {
    // 259 = Flame pip (color index 5), 260 = Frost pip (color index 6), 261 = Wind pip (color index 7)
    if (elem == ELEM_FLAME) return 259;
    if (elem == ELEM_FROST) return 260;
    if (elem == ELEM_WIND)  return 261;
    return 0;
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
    PAL_OBJ_MEM[16 + 5] = RGB15(31, 11,  4); // Flame pip
    PAL_OBJ_MEM[16 + 6] = RGB15( 8, 25, 31); // Frost pip
    PAL_OBJ_MEM[16 + 7] = RGB15(12, 31, 18); // Wind pip

    // Clear first 128 BG tiles
    for (int i = 0; i < (128 * 16); i++) {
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

    init_hud_font();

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

    // OBJ Tile 259: Flame pip (uses palette color 5)
    static const uint32_t flame_pip_rows[8] = {
        0x00000000, 0x00055000, 0x00511500, 0x00511500,
        0x00055000, 0x00000000, 0x00000000, 0x00000000
    };
    write_tile4(&OBJ_VRAM_BASE[259 * 16], flame_pip_rows);

    // OBJ Tile 260: Frost pip (uses palette color 6)
    static const uint32_t frost_pip_rows[8] = {
        0x00000000, 0x00066000, 0x00611600, 0x00611600,
        0x00066000, 0x00000000, 0x00000000, 0x00000000
    };
    write_tile4(&OBJ_VRAM_BASE[260 * 16], frost_pip_rows);

    // OBJ Tile 261: Wind pip (uses palette color 7)
    static const uint32_t wind_pip_rows[8] = {
        0x00000000, 0x00077000, 0x00711700, 0x00711700,
        0x00077000, 0x00000000, 0x00000000, 0x00000000
    };
    write_tile4(&OBJ_VRAM_BASE[261 * 16], wind_pip_rows);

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
            enemies[i].hit_timer = 0;
            enemies[i].react_timer = 0;
            enemies[i].last_elem = ELEM_NONE;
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

static void apply_enemy_hit(int i, int base_dmg, Element elem) {
    int dmg = base_dmg;
    int reacted = 0;

    if (enemies[i].last_elem != ELEM_NONE && enemies[i].last_elem != elem) {
        dmg += 2;
        score += 25;
        reacted = 1;
    }

    enemies[i].hp -= dmg;
    enemies[i].hit_timer = 7;
    if (reacted) {
        enemies[i].react_timer = 14;
        enemies[i].last_elem = ELEM_NONE;
    } else {
        enemies[i].last_elem = elem;
    }

    if (enemies[i].hp <= 0) {
        enemies[i].active = 0;
        score += 50;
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
            apply_enemy_hit(i, 1, PARTY[active_char].elem);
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
            apply_enemy_hit(i, PARTY[active_char].power, PARTY[active_char].elem);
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
    OAM_MEM[idx * 4 + 0] = 0x0200;
}

int main(void) {
    REG_BG0CNT = (30 << 8);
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

                if (enemies[i].hit_timer > 0) enemies[i].hit_timer--;
                if (enemies[i].react_timer > 0) enemies[i].react_timer--;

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

        sync_enemy_palette();
        update_hud();

        // Hero sprite (OAM 0)
        uint16_t hero_y = (uint16_t)((py >> 8) & 0xFF);
        uint16_t hero_x = (uint16_t)((px >> 8) & 0x1FF);
        set_obj(0, hero_y, hero_x, (1 << 12) | 256);

        // Elemental strike orb (OAM 1)
        if (atk_timer > 0) {
            uint16_t oy = (uint16_t)(((py >> 8) + vy * 8) & 0xFF);
            uint16_t ox = (uint16_t)(((px >> 8) + hx * 8) & 0x1FF);
            set_obj(1, oy, ox, (1 << 12) | 258);
        } else {
            hide_obj(1);
        }

        // Enemies (OAM 2..6) and elemental mark pips (OAM 7..11)
        for (int i = 0; i < MAX_ENEMIES; i++) {
            int mark_obj = 7 + i;
            if (enemies[i].active) {
                int ex_raw = enemies[i].x >> 8;
                int ey_raw = enemies[i].y >> 8;
                uint16_t ey = (uint16_t)(ey_raw & 0xFF);
                uint16_t ex = (uint16_t)(ex_raw & 0x1FF);
                set_obj(2 + i, ey, ex, (1 << 12) | 257);

                uint16_t pip_tile = get_element_pip_tile(enemies[i].last_elem);
                if (pip_tile != 0) {
                    uint16_t my = (uint16_t)((ey_raw - 6) & 0xFF);
                    uint16_t mx = (uint16_t)(ex_raw & 0x1FF);
                    set_obj(mark_obj, my, mx, (1 << 12) | pip_tile);
                } else {
                    hide_obj(mark_obj);
                }
            } else {
                hide_obj(2 + i);
                hide_obj(mark_obj);
            }
        }
    }
    return 0;
}
