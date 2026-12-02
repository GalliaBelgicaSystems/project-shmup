// Garage navigation + shop text/actions. No OAM here: game.c draws the
// returned strings into the borrowed text pool.
#include "garage.h"
#include "inventory.h"
#include "equipment.h"

static int main_row;
static int shop_row;
static int preview[SLOT_COUNT];

void gar_reset(void) { main_row = 0; }

void gar_move(int d) {
    main_row += d;
    if (main_row < 0) main_row = 0;
    if (main_row > GAR_MAIN_N - 1) main_row = GAR_MAIN_N - 1;
}

int gar_row(void) { return main_row; }

void gar_shop_reset(void) {
    shop_row = 0;
    for (int s = 0; s < SLOT_COUNT; s++) preview[s] = inv_equipped(s);
}

void gar_shop_move(int d) {
    shop_row += d;
    if (shop_row < 0) shop_row = 0;
    if (shop_row > GAR_SHOP_N - 1) shop_row = GAR_SHOP_N - 1;
}

void gar_shop_opt(int d) {
    int p = preview[shop_row] + d;
    if (p < LVL_STOCK) p = LVL_MAX;
    if (p > LVL_MAX) p = LVL_STOCK;
    preview[shop_row] = p;
}

int gar_shop_row(void) { return shop_row; }

// Row text: ">GUN AUTO 120" (cursor+price), " ARMOR MG OWN" (owned),
// " ENG TUNED *" (equipped). Numbers via subtract loops (tiny).
void gar_shop_text(int slot, char *buf, int cap) {
    int n = 0;
    if (n < cap - 1) buf[n++] = (slot == shop_row) ? '>' : ' ';
    const char *sn = slot_name(slot);
    while (*sn && n < cap - 1) buf[n++] = *sn++;
    if (n < cap - 1) buf[n++] = ' ';
    int lvl = (slot == shop_row) ? preview[slot] : (int)inv_equipped(slot);
    const char *nm = eq_name(slot, lvl);
    while (*nm && n < cap - 1) buf[n++] = *nm++;
    if (n < cap - 1) buf[n++] = ' ';
    if (lvl == (int)inv_equipped(slot)) {
        if (n < cap - 1) buf[n++] = '*';
    } else if (inv_owned(slot, lvl)) {
        static const char OWN[] = { 'O','W','N' };
        for (int k = 0; k < 3 && n < cap - 1; k++) buf[n++] = OWN[k];
    } else {
        int price = EQ_PRICE[slot][lvl];
        int h = 0;
        while (price >= 100 && n < cap - 1) { price -= 100; h++; }
        if (h > 0) {
            if (n < cap - 1) buf[n++] = (char)('0' + h);
        }
        int t = 0;
        while (price >= 10 && n < cap - 1) { price -= 10; t++; }
        if (h > 0 || t > 0) {
            if (n < cap - 1) buf[n++] = (char)('0' + t);
        }
        if (n < cap - 1) buf[n++] = (char)('0' + price);
    }
    buf[n] = 0;
}

int gar_buy(void) {
    return inv_buy_equip(shop_row, preview[shop_row]);
}

int gar_lacking(void) {
    int lvl = preview[shop_row];
    if (inv_owned(shop_row, lvl)) return 0;
    int lack = EQ_PRICE[shop_row][lvl] - inv_credits();
    return lack < 0 ? 0 : lack;
}
