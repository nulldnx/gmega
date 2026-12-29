#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

typedef struct { uint8_t r, g, b; } Color;
typedef struct { char ch; uint8_t r, g, b; bool bold; } Cell;

/* Paleta Gruvbox Material Dark */
static const Color BG     = { 0x28, 0x28, 0x28 };
static const Color DARK   = { 0x50, 0x49, 0x45 };
static const Color GRAY   = { 0x92, 0x83, 0x74 };
static const Color CREAM  = { 0xEB, 0xDB, 0xB2 };
static const Color GREEN  = { 0xA9, 0xB6, 0x65 };
static const Color AQUA   = { 0x89, 0xB4, 0x82 };
static const Color BLUE   = { 0x7D, 0xAE, 0xA3 };
static const Color YELLOW = { 0xD8, 0xA6, 0x57 };
static const Color ORANGE = { 0xE7, 0x8A, 0x4E };
static const Color RED    = { 0xEA, 0x69, 0x62 };
static const Color PURPLE = { 0xD3, 0x86, 0x9B };

static const Color ACCENTS[] = {
    { 0xEB, 0xDB, 0xB2 }, { 0xD8, 0xA6, 0x57 }, { 0xE7, 0x8A, 0x4E },
    { 0xEA, 0x69, 0x62 }, { 0xD3, 0x86, 0x9B }, { 0x7D, 0xAE, 0xA3 },
    { 0x89, 0xB4, 0x82 }, { 0xA9, 0xB6, 0x65 },
};
static const int NUM_ACCENTS = (int)(sizeof(ACCENTS) / sizeof(ACCENTS[0]));

enum {
    E_MET = 0,   /* casco amarillo pequeño */
    E_BOT,       /* robot soldado rojo */
    E_DRONE,     /* dron volador violeta */
    E_TANK       /* mini-tanque acorazado */
};

typedef struct {
    int type;
    float x, y;
    float base_y;
    float speed;
    float phase;
    int hp;
    int w, h;
    double hit_flash;
    double next_shot;
    bool active;
} Enemy;

typedef struct {
    float x, y;
    float vx;
    bool from_player;
    bool big;
    bool active;
} Bullet;

typedef struct {
    float x, y;
    float vx, vy;
    float age, life;
    Color col;
    char ch;
    bool active;
} Particle;

typedef struct {
    float x;
    int y;
    int w;
    bool active;
} Platform;

typedef struct { int x, y; float phase; Color col; } Star;

#define MAX_ENEMIES 10
#define MAX_BULLETS 24
#define MAX_PARTS 90
#define MAX_PLATS 5
#define MAX_STARS 110

static volatile sig_atomic_t g_running = 1;
static volatile sig_atomic_t g_resized = 1;
static struct termios g_old_tty;
static bool g_tty_saved = false;

static void handle_sigint(int s) { (void)s; g_running = 0; }
static void handle_sigwinch(int s) { (void)s; g_resized = 1; }
static void restore_tty(void) {
    if (g_tty_saved) { tcsetattr(STDIN_FILENO, TCSADRAIN, &g_old_tty); g_tty_saved = false; }
    const char *seq = "\033[0m\033[?25h\033[?1049l";
    (void)!write(STDOUT_FILENO, seq, strlen(seq));
}
static double rand_d(void) { return (double)rand() / (double)RAND_MAX; }
static int rand_ri(int lo, int hi) { return hi <= lo ? lo : lo + (rand() % (hi - lo + 1)); }
static void get_term_size(int *cols, int *rows) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        *cols = ws.ws_col; *rows = ws.ws_row;
    } else { *cols = 80; *rows = 24; }
}
static double now_sec(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}
static void put_cell(Cell *fb, int cols, int rows, int x, int y, char ch, Color c, bool bold) {
    if (x < 0 || x >= cols || y < 0 || y >= rows || ch == ' ') return;
    fb[y * cols + x] = (Cell){ ch, c.r, c.g, c.b, bold };
}
static void put_str(Cell *fb, int cols, int rows, int x, int y, const char *s, Color c, bool bold) {
    for (int i = 0; s[i] != '\0'; i++) put_cell(fb, cols, rows, x + i, y, s[i], c, bold);
}
typedef struct { char *data; size_t len, cap; } Buf;
static void buf_append(Buf *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 32768;
        while (ncap < b->len + n + 1) ncap *= 2;
        char *p = realloc(b->data, ncap); if (!p) return;
        b->data = p; b->cap = ncap;
    }
    memcpy(b->data + b->len, s, n); b->len += n; b->data[b->len] = '\0';
}

static void spawn_explosion(Particle *parts, float x, float y, Color base, int count) {
    int n = 0;
    for (int i = 0; i < MAX_PARTS && n < count; i++) {
        if (parts[i].active) continue;
        double ang = rand_d() * 6.28318;
        double spd = 5.0 + rand_d() * 14.0;
        parts[i].active = true;
        parts[i].x = x;
        parts[i].y = y;
        parts[i].vx = (float)(cos(ang) * spd * 1.4);
        parts[i].vy = (float)(sin(ang) * spd * 0.7);
        parts[i].age = 0.0f;
        parts[i].life = 0.35f + (float)rand_d() * 0.45f;
        parts[i].col = (n % 3 == 0) ? CREAM : ((n % 2 == 0) ? YELLOW : base);
        parts[i].ch = (n % 3 == 0) ? '*' : ((n % 2 == 0) ? '+' : 'o');
        n++;
    }
}

static void fire_bullet(Bullet *bullets, float x, float y, float vx, bool from_player, bool big) {
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (bullets[i].active) continue;
        bullets[i] = (Bullet){ x, y, vx, from_player, big, true };
        return;
    }
}

static void spawn_enemy(Enemy *enemies, int cols, int ground_y, double now) {
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (enemies[i].active) continue;
        int roll = rand() % 100;
        int type, w = 5, h = 3, hp = 1;
        float spd = 9.0f;
        float ey = (float)(ground_y - 3);

        if (roll < 34) {
            type = E_MET; w = 5; h = 2; hp = 1; spd = 7.5f;
            ey = (float)(ground_y - 2);
        } else if (roll < 64) {
            type = E_BOT; w = 5; h = 4; hp = 2; spd = 6.5f;
            ey = (float)(ground_y - 4);
        } else if (roll < 88) {
            type = E_DRONE; w = 5; h = 2; hp = 1; spd = 11.0f;
            ey = (float)rand_ri(ground_y - 9, ground_y - 5);
        } else {
            type = E_TANK; w = 8; h = 3; hp = 4; spd = 4.5f;
            ey = (float)(ground_y - 3);
        }

        enemies[i] = (Enemy){
            type, (float)(cols + 2), ey, ey, spd, (float)(rand_d() * 6.28318),
            hp, w, h, 0.0, now + 0.9 + rand_d() * 1.4, true
        };
        return;
    }
}

static void draw_hero(Cell *fb, int cols, int rows, int x, int y, bool step, bool in_air, bool firing) {
    /* Héroe estilo Mega Man NES: 4 filas x 5 cols mirando a la derecha */
    put_str(fb, cols, rows, x, y,     " .-. ", BLUE, true);     /* casco */
    put_str(fb, cols, rows, x, y + 1, " [o] ", BLUE, true);
    put_cell(fb, cols, rows, x + 2, y + 1, 'o', CREAM, true);   /* cara/visor */
    if (firing) {
        put_str(fb, cols, rows, x, y + 2, "/|]*", AQUA, true);  /* buster cuadrado con fogonazo */
        put_cell(fb, cols, rows, x + 3, y + 2, '*', YELLOW, true);
    } else {
        put_str(fb, cols, rows, x, y + 2, "/|]-", AQUA, true);
    }
    if (in_air) {
        put_str(fb, cols, rows, x, y + 3, "/   \\", BLUE, true);
    } else {
        put_str(fb, cols, rows, x, y + 3, step ? " / \\ " : " | | ", BLUE, true);
    }
}

int main(void) {
    srand((unsigned int)(time(NULL) ^ getpid()));
    struct sigaction sa_i = {0}; sa_i.sa_handler = handle_sigint;
    sigaction(SIGINT, &sa_i, NULL); sigaction(SIGTERM, &sa_i, NULL);
    struct sigaction sa_w = {0}; sa_w.sa_handler = handle_sigwinch;
    sigaction(SIGWINCH, &sa_w, NULL);

    if (tcgetattr(STDIN_FILENO, &g_old_tty) == 0) {
        g_tty_saved = true;
        struct termios raw = g_old_tty;
        raw.c_lflag &= (tcflag_t)~(ICANON | ECHO);
        raw.c_cc[VMIN] = 0; raw.c_cc[VTIME] = 0;
        tcsetattr(STDIN_FILENO, TCSADRAIN, &raw);
    }
    atexit(restore_tty);

    char init_seq[128];
    int init_len = snprintf(init_seq, sizeof(init_seq), "\033[?1049h\033[?25l\033[48;2;%u;%u;%um\033[2J\033[H", BG.r, BG.g, BG.b);
    (void)!write(STDOUT_FILENO, init_seq, (size_t)init_len);

    int cols = 80, rows = 24;
    Cell *fb = NULL, *prev_fb = NULL;
    Enemy enemies[MAX_ENEMIES];
    Bullet bullets[MAX_BULLETS];
    Particle parts[MAX_PARTS];
    Platform plats[MAX_PLATS];
    Star stars[MAX_STARS];
    memset(enemies, 0, sizeof(enemies));
    memset(bullets, 0, sizeof(bullets));
    memset(parts, 0, sizeof(parts));
    memset(plats, 0, sizeof(plats));

    int ground_y = 20;
    int hero_x = 12;
    float hero_y = 16.0f;
    float hero_vy = 0.0f;
    float scroll = 0.0f;
    int score = 0;
    int shot_count = 0;
    bool paused = false;
    double fire_anim_until = 0.0;
    double next_shot = now_sec() + 0.3;
    double next_enemy = now_sec() + 0.5;
    double last_time = now_sec(), t_elapsed = 0.0;
    Buf out = {0};

    while (g_running) {
        double now = now_sec();
        double dt = now - last_time; if (dt > 0.1) dt = 0.1;
        last_time = now;

        for (;;) {
            fd_set rfds; FD_ZERO(&rfds); FD_SET(STDIN_FILENO, &rfds);
            struct timeval tv = {0, 0};
            if (select(STDIN_FILENO + 1, &rfds, NULL, NULL, &tv) <= 0) break;
            unsigned char ch = 0;
            if (read(STDIN_FILENO, &ch, 1) <= 0) break;
            if (ch == 'q' || ch == 'Q' || ch == 3) { g_running = 0; break; }
            else if (ch == 27) {
                fd_set efds; FD_ZERO(&efds); FD_SET(STDIN_FILENO, &efds);
                struct timeval etv = {0, 10000};
                if (select(STDIN_FILENO + 1, &efds, NULL, NULL, &etv) > 0) {
                    unsigned char seq[2] = {0, 0};
                    if (read(STDIN_FILENO, &seq[0], 1) > 0 && seq[0] == '[' &&
                        read(STDIN_FILENO, &seq[1], 1) > 0 && seq[1] == 'A') {
                        if (hero_y >= ground_y - 4.05f) hero_vy = -21.0f;
                    }
                } else { g_running = 0; break; }
            } else if (ch == 'w' || ch == 'W' || ch == 'k' || ch == 'K') {
                if (hero_y >= ground_y - 4.05f) hero_vy = -21.0f;
            } else if (ch == 'f' || ch == 'F' || ch == '\n') {
                fire_bullet(bullets, (float)(hero_x + 6), hero_y + 2.0f, 44.0f, true, true);
                fire_anim_until = now + 0.2;
            } else if (ch == ' ' || ch == 'p' || ch == 'P') {
                paused = !paused;
            } else if (ch == 'r' || ch == 'R') {
                g_resized = 1;
            }
        }
        if (!g_running) break;

        if (g_resized) {
            g_resized = 0;
            get_term_size(&cols, &rows);
            free(fb); free(prev_fb);
            size_t total = (size_t)cols * (size_t)rows;
            fb = calloc(total, sizeof(Cell));
            prev_fb = calloc(total, sizeof(Cell));
            for (size_t i = 0; i < total; i++) prev_fb[i].ch = 0;
            ground_y = rows - 4;
            if (ground_y < 10) ground_y = 10;
            hero_x = (cols > 40) ? 14 : 6;
            hero_y = (float)(ground_y - 4);
            hero_vy = 0.0f;
            memset(enemies, 0, sizeof(enemies));
            memset(bullets, 0, sizeof(bullets));
            memset(parts, 0, sizeof(parts));
            for (int i = 0; i < MAX_STARS; i++) {
                stars[i].x = rand_ri(0, cols - 1);
                stars[i].y = rand_ri(0, ground_y > 6 ? ground_y - 5 : 2);
                stars[i].phase = (float)(rand_d() * 6.28318);
                stars[i].col = (i % 3 == 0) ? ACCENTS[i % NUM_ACCENTS] : GRAY;
            }
            for (int i = 0; i < MAX_PLATS; i++) {
                plats[i].active = true;
                plats[i].x = (float)(i * (cols / 4 + 8));
                plats[i].y = ground_y - rand_ri(5, 8);
                plats[i].w = rand_ri(7, 12);
            }
            char clr[48];
            int clen = snprintf(clr, sizeof(clr), "\033[48;2;%u;%u;%um\033[2J", BG.r, BG.g, BG.b);
            (void)!write(STDOUT_FILENO, clr, (size_t)clen);
        }

        if (!paused && fb && prev_fb) {
            t_elapsed += dt;
            scroll += 12.0f * (float)dt;

            /* Spawn enemigos */
            if (now >= next_enemy) {
                spawn_enemy(enemies, cols, ground_y, now);
                next_enemy = now + 0.95 + rand_d() * 1.1;
            }

            /* Plataformas */
            for (int i = 0; i < MAX_PLATS; i++) {
                plats[i].x -= 12.0f * (float)dt;
                if (plats[i].x + plats[i].w < 0) {
                    plats[i].x = (float)(cols + rand_ri(4, 18));
                    plats[i].y = ground_y - rand_ri(5, 8);
                    plats[i].w = rand_ri(7, 12);
                }
            }

            /* Física del héroe (salto automático al esquivar disparos o enemigos cercanos) */
            bool on_ground = (hero_y >= ground_y - 4.0f);
            if (on_ground) {
                for (int i = 0; i < MAX_BULLETS; i++) {
                    if (bullets[i].active && !bullets[i].from_player &&
                        bullets[i].x > hero_x && bullets[i].x < hero_x + 16 &&
                        bullets[i].y >= ground_y - 4) {
                        hero_vy = -21.0f;
                        break;
                    }
                }
                for (int i = 0; i < MAX_ENEMIES; i++) {
                    if (enemies[i].active && enemies[i].x > hero_x && enemies[i].x < hero_x + 14 &&
                        enemies[i].y + enemies[i].h >= ground_y - 2) {
                        hero_vy = -22.0f;
                        break;
                    }
                }
            }
            hero_vy += 48.0f * (float)dt;
            hero_y += hero_vy * (float)dt;
            if (hero_y >= ground_y - 4.0f) { hero_y = (float)(ground_y - 4); hero_vy = 0.0f; }

            /* Disparo automático del héroe cuando hay enemigos en pantalla */
            bool enemy_ahead = false;
            for (int i = 0; i < MAX_ENEMIES; i++) {
                if (enemies[i].active && enemies[i].x > hero_x + 4 && enemies[i].x < cols - 2) {
                    enemy_ahead = true;
                    break;
                }
            }
            if ((enemy_ahead || rand() % 18 == 0) && now >= next_shot) {
                shot_count++;
                bool big = (shot_count % 5 == 0);
                fire_bullet(bullets, (float)(hero_x + 6), hero_y + 2.0f, big ? 48.0f : 40.0f, true, big);
                fire_anim_until = now + 0.18;
                next_shot = now + (enemy_ahead ? 0.24 : 0.75);
            }

            /* Actualizar enemigos */
            for (int i = 0; i < MAX_ENEMIES; i++) {
                Enemy *e = &enemies[i];
                if (!e->active) continue;
                e->x -= e->speed * (float)dt;
                if (e->type == E_DRONE) {
                    e->y = e->base_y + sinf((float)t_elapsed * 3.0f + e->phase) * 1.8f;
                }
                if ((e->type == E_MET || e->type == E_BOT) && e->x > hero_x + 14 && e->x < cols - 3 && now >= e->next_shot) {
                    fire_bullet(bullets, e->x - 1.0f, e->y + (float)(e->h / 2), -24.0f, false, false);
                    e->next_shot = now + 1.8 + rand_d() * 1.6;
                }
                if (e->x + e->w < -2) e->active = false;
            }

            /* Actualizar proyectiles y colisiones */
            for (int i = 0; i < MAX_BULLETS; i++) {
                Bullet *b = &bullets[i];
                if (!b->active) continue;
                b->x += b->vx * (float)dt;
                if (b->x < -2 || b->x > cols + 2) { b->active = false; continue; }

                if (b->from_player) {
                    for (int j = 0; j < MAX_ENEMIES; j++) {
                        Enemy *e = &enemies[j];
                        if (!e->active) continue;
                        if (b->x >= e->x - 1.0f && b->x <= e->x + e->w &&
                            b->y >= e->y - 0.8f && b->y <= e->y + e->h) {
                            e->hp -= (b->big ? 2 : 1);
                            e->hit_flash = now + 0.08;
                            b->active = false;
                            if (e->hp <= 0) {
                                Color ec = (e->type == E_MET) ? YELLOW : ((e->type == E_BOT) ? RED : ((e->type == E_DRONE) ? PURPLE : ORANGE));
                                spawn_explosion(parts, e->x + e->w / 2.0f, e->y + e->h / 2.0f, ec, (e->type == E_TANK) ? 22 : 12);
                                score += (e->type == E_TANK) ? 500 : ((e->type == E_BOT) ? 200 : 100);
                                e->active = false;
                            } else {
                                spawn_explosion(parts, b->x, b->y, CREAM, 4);
                            }
                            break;
                        }
                    }
                }
            }

            /* Partículas */
            for (int i = 0; i < MAX_PARTS; i++) {
                Particle *p = &parts[i];
                if (!p->active) continue;
                p->age += (float)dt;
                p->vy += 12.0f * (float)dt;
                p->x += p->vx * (float)dt;
                p->y += p->vy * (float)dt;
                if (p->age >= p->life) p->active = false;
            }

            /* Limpiar framebuffer */
            for (int i = 0; i < cols * rows; i++) fb[i] = (Cell){ ' ', BG.r, BG.g, BG.b, false };

            /* 1. Estrellas y luna */
            for (int i = 0; i < MAX_STARS; i++) {
                double tw = sin(t_elapsed * 1.8 + stars[i].phase);
                if (tw < -0.6) continue;
                put_cell(fb, cols, rows, stars[i].x, stars[i].y, (tw > 0.45 && i % 6 == 0) ? '*' : '.', stars[i].col, tw > 0.45);
            }
            if (cols > 24 && ground_y > 10) {
                put_str(fb, cols, rows, cols - 12, 1, " .-. ", CREAM, true);
                put_str(fb, cols, rows, cols - 12, 2, "(   )", CREAM, true);
                put_str(fb, cols, rows, cols - 12, 3, " '-' ", YELLOW, false);
            }

            /* 2. Edificios / fortaleza lejana en parallax */
            int bg_off = (int)(scroll * 0.25f);
            for (int gx = -12; gx < cols + 12; gx += 12) {
                int bx = gx - (bg_off % 12);
                int idx = (gx + bg_off) / 12;
                int bh = 3 + (abs(idx * 5 + 3) % (ground_y > 14 ? 6 : 3));
                for (int h = 0; h < bh; h++) {
                    int y = ground_y - 1 - h;
                    for (int k = 0; k < 8; k++) {
                        if (h == bh - 1) put_cell(fb, cols, rows, bx + k, y, '_', DARK, false);
                        else if (k == 0 || k == 7) put_cell(fb, cols, rows, bx + k, y, '|', DARK, false);
                        else if ((k % 2 == 1) && ((idx + h + k) % 4 == 0)) {
                            put_cell(fb, cols, rows, bx + k, y, '.', (idx % 3 == 0) ? YELLOW : ((idx % 3 == 1) ? PURPLE : AQUA), false);
                        }
                    }
                }
            }

            /* 3. Plataformas metálicas */
            for (int i = 0; i < MAX_PLATS; i++) {
                int px = (int)plats[i].x;
                put_cell(fb, cols, rows, px, plats[i].y, '[', BLUE, true);
                for (int k = 1; k < plats[i].w - 1; k++) {
                    put_cell(fb, cols, rows, px + k, plats[i].y, (k % 2 == 0) ? '=' : '-', BLUE, false);
                }
                put_cell(fb, cols, rows, px + plats[i].w - 1, plats[i].y, ']', BLUE, true);
            }

            /* 4. Suelo industrial desplazándose */
            int iscroll = (int)scroll;
            for (int x = 0; x < cols; x++) {
                int tx = (x + iscroll) & 3;
                put_cell(fb, cols, rows, x, ground_y, (tx == 0) ? '+' : '=', BLUE, true);
                if (ground_y + 1 < rows) put_cell(fb, cols, rows, x, ground_y + 1, (tx == 2) ? '#' : '-', DARK, false);
                if (ground_y + 2 < rows) put_cell(fb, cols, rows, x, ground_y + 2, (tx == 0) ? '|' : '_', DARK, false);
                if (ground_y + 3 < rows) put_cell(fb, cols, rows, x, ground_y + 3, (tx == 1) ? '.' : '=', DARK, false);
            }

            /* 5. Enemigos */
            for (int i = 0; i < MAX_ENEMIES; i++) {
                Enemy *e = &enemies[i];
                if (!e->active) continue;
                int ex = (int)e->x, ey = (int)e->y;
                bool flash = (now < e->hit_flash);
                if (e->type == E_MET) {
                    put_str(fb, cols, rows, ex, ey,     " .-. ", flash ? CREAM : YELLOW, true);
                    put_str(fb, cols, rows, ex, ey + 1, "<(_)>", flash ? CREAM : ORANGE, true);
                } else if (e->type == E_BOT) {
                    put_str(fb, cols, rows, ex, ey,     " /\"\\ ", flash ? CREAM : RED, true);
                    put_str(fb, cols, rows, ex, ey + 1, "<[o] ", flash ? CREAM : RED, true);
                    put_str(fb, cols, rows, ex, ey + 2, " |=| ", flash ? CREAM : GRAY, false);
                    put_str(fb, cols, rows, ex, ey + 3, " / \\ ", flash ? CREAM : DARK, false);
                } else if (e->type == E_DRONE) {
                    bool flap = ((int)(t_elapsed * 8.0) % 2) == 0;
                    put_str(fb, cols, rows, ex, ey,     flap ? "\\~~~/" : "-~~~-", flash ? CREAM : PURPLE, true);
                    put_str(fb, cols, rows, ex, ey + 1, " (o) ", flash ? CREAM : ORANGE, true);
                } else {
                    put_str(fb, cols, rows, ex, ey,     "  .--.  ", flash ? CREAM : ORANGE, true);
                    put_str(fb, cols, rows, ex, ey + 1, "<=[##]| ", flash ? CREAM : RED, true);
                    put_str(fb, cols, rows, ex, ey + 2, "o-o--o-o", flash ? CREAM : GRAY, false);
                }
            }

            /* 6. Héroe */
            bool step = ((int)(t_elapsed * 10.0) % 2) == 0;
            bool in_air = (hero_y < ground_y - 4.05f);
            bool firing = (now < fire_anim_until);
            draw_hero(fb, cols, rows, hero_x, (int)hero_y, step, in_air, firing);

            /* 7. Proyectiles */
            for (int i = 0; i < MAX_BULLETS; i++) {
                Bullet *b = &bullets[i];
                if (!b->active) continue;
                int bx = (int)b->x, by = (int)b->y;
                if (b->from_player) {
                    if (b->big) {
                        put_str(fb, cols, rows, bx - 1, by, "(O)", AQUA, true);
                        put_cell(fb, cols, rows, bx, by, 'O', CREAM, true);
                    } else {
                        put_cell(fb, cols, rows, bx, by, '*', YELLOW, true);
                    }
                } else {
                    put_cell(fb, cols, rows, bx, by, 'o', RED, true);
                }
            }

            /* 8. Explosiones */
            for (int i = 0; i < MAX_PARTS; i++) {
                Particle *p = &parts[i];
                if (!p->active) continue;
                put_cell(fb, cols, rows, (int)p->x, (int)p->y, p->ch, p->col, p->age < 0.2f);
            }

            /* 9. HUD retro NES */
            char hud[48];
            put_str(fb, cols, rows, 2, 1, "MEGA-C", BLUE, true);
            snprintf(hud, sizeof(hud), "SCORE %06d", score);
            put_str(fb, cols, rows, 10, 1, hud, CREAM, true);
            put_str(fb, cols, rows, 2, 2, "HP", YELLOW, true);
            for (int h = 0; h < 8; h++) put_cell(fb, cols, rows, 5 + h, 2, '|', (h < 2) ? RED : ((h < 5) ? YELLOW : GREEN), true);

            /* Render incremental */
            out.len = 0; char tmp[64];
            int lr = -1, lg = -1, lb = -1, lbold = -1;
            int nbg = snprintf(tmp, sizeof(tmp), "\033[48;2;%u;%u;%um", BG.r, BG.g, BG.b);
            buf_append(&out, tmp, (size_t)nbg);
            for (int y = 0; y < rows; y++) {
                for (int x = 0; x < cols; x++) {
                    int idx = y * cols + x;
                    Cell *c = &fb[idx], *p = &prev_fb[idx];
                    if (c->ch == p->ch && c->r == p->r && c->g == p->g && c->b == p->b && c->bold == p->bold) continue;
                    int n = snprintf(tmp, sizeof(tmp), "\033[%d;%dH", y + 1, x + 1);
                    buf_append(&out, tmp, (size_t)n);
                    if (c->r != lr || c->g != lg || c->b != lb || (int)c->bold != lbold) {
                        n = snprintf(tmp, sizeof(tmp), "\033[%d;38;2;%u;%u;%um", c->bold ? 1 : 0, c->r, c->g, c->b);
                        buf_append(&out, tmp, (size_t)n);
                        lr = c->r; lg = c->g; lb = c->b; lbold = (int)c->bold;
                    }
                    buf_append(&out, &c->ch, 1); *p = *c;
                }
            }
            if (out.len > (size_t)nbg) (void)!write(STDOUT_FILENO, out.data, out.len);
        }
        struct timespec ts = { 0, 33000000L }; /* ~30 FPS */
        nanosleep(&ts, NULL);
    }
    free(fb); free(prev_fb); free(out.data);
    return 0;
}
