/*
 * MENU (≡ in the top bar): the meters with their names and the DSP load in %, and the places that are not the
 * footswitch modes as eight cards: CADEIA, AFINADOR, PRESETS, CONTROLES, LOOPER, BATERIA, EQ GLOBAL, GLOBAL.
 * A place chosen replaces the menu (‹ / EXIT there come back to where ≡ was tapped).
 *
 * Controls: MENU turns = a card, MENU press = open it, EXIT = back. Touch: tap a card = open it.
 */
#include "ui/images/icons.h"
#include "ui/i18n.h"
#include "ui/theme.h"
#include "ui/ui_internal.h"
#include "ui/widgets/top_bar.h"
#include "platform/sdram.h"
#include "ui/sdram_code.h"           /* last: this screen runs from SDRAM */

#define GRID_Y    (UI_TOPBAR_H + 10)  /* the meters, DSP and RAM are in the top bar, named (ProMod) */
#define GRID_GAP  8
#define CARDS     8
#define CARD_W    ((UI_W - 2 * UI_PAD - 3 * GRID_GAP) / 4)
#define CARD_H    ((UI_H - GRID_Y - 6 - GRID_GAP) / 2)
#define C_FRAME   0x2A2926

static const struct {
    uint16_t name;                          /* message id */
    const lv_image_dsc_t *icon;
    enum screen_id id;
    int tab;                                /* a main screen: shown as a tab (no way back) */
} items[CARDS] = {
    { MSG_MENU_CHAIN, &icon_m_chain, SCR_CHAIN, 1 },        { MSG_SHARED_FN_TUNER, &icon_g_tuner, SCR_TUNER, 1 },
    { MSG_MENU_PRESETS, &icon_g_presets, SCR_PRESETS, 0 },  { MSG_MENU_CONTROLS, &icon_g_controls, SCR_CONTROL_MAP, 0 },
    { MSG_MENU_LOOPER, &icon_m_looper, SCR_LOOPER, 0 },     { MSG_SHARED_FN_DRUM, &icon_m_drum, SCR_DRUM, 0 },
    { MSG_EQ_TITLE, &icon_g_eq, SCR_EQ, 0 },                { MSG_MENU_GLOBAL, &icon_m_global, SCR_SETTINGS, 0 },
};

static struct {
    lv_obj_t *card[CARDS], *icon[CARDS], *name[CARDS];
    int sel;
} s SDRAM_BSS;

static void open(struct ui_ctx *ui, int i)
{
    s.sel = i;
    ui_back();                              /* the menu goes; back from the place returns where ≡ was tapped */
    if (items[i].tab)
        ui_tab(items[i].id);
    else if (ui->current != items[i].id)
        ui_go(items[i].id);
}

static void on_card(struct ui_ctx *ui, const struct gesture *g)
{
    if (g->kind == GESTURE_TAP)
        open(ui, g->tag);
}

static void create(struct ui_ctx *ui, lv_obj_t *root)
{
    (void)ui;
    for (int i = 0; i < CARDS; i++) {
        int x = UI_PAD + i % 4 * (CARD_W + GRID_GAP), y = GRID_Y + i / 4 * (CARD_H + GRID_GAP);
        lv_obj_t *c = theme_box(root, x, y, CARD_W, CARD_H, C_BG);
        lv_obj_set_style_radius(c, 4, 0);
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_outline_color(c, rgb(C_ACCENT), 0);
        lv_obj_set_style_outline_pad(c, 2, 0);
        gesture_bind(c, on_card, i);
        s.card[i] = c;
        s.icon[i] = theme_icon(c, items[i].icon, C_LABEL);
        lv_obj_align(s.icon[i], LV_ALIGN_TOP_MID, 0, CARD_H / 2 - 26);
        s.name[i] = theme_label(c, &font_tag_12, C_TEXT, 1);
        lv_label_set_text_static(s.name[i], T(items[i].name));
        lv_obj_align(s.name[i], LV_ALIGN_TOP_MID, 0, CARD_H / 2 + 6);
    }
}

static void enter(struct ui_ctx *ui)
{
    (void)ui;
}

static void refresh(struct ui_ctx *ui)
{
    (void)ui;
    top_bar_sub("MENU");
    for (int i = 0; i < CARDS; i++) {
        int on = i == s.sel;
        theme_set_border(s.card[i], on ? C_ACCENT : C_FRAME);
        lv_obj_set_style_outline_width(s.card[i], on ? 2 : 0, 0);
        theme_set_icon(s.icon[i], items[i].icon, on ? C_ACCENT : C_LABEL);
    }
}

static int input(struct ui_ctx *ui, const struct input_event *ev)
{
    int d = ui_turned(ev, ENC_MENU);
    if (d) {
        s.sel = ((s.sel + d) % CARDS + CARDS) % CARDS;
        ui->rev++;
        return 1;
    }
    if (ui_pressed(ev, BTN_MENU)) {
        open(ui, s.sel);
        return 1;
    }
    return 0;
}

const struct screen screen_menu = { create, enter, refresh, input, 0, 0 };
