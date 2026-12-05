#ifndef MDZ25_BT_PAIR_H
#define MDZ25_BT_PAIR_H
void mdz_bt_pair_start(void (*changed)(void));
int mdz_bt_pairing(void);
int mdz_bt_pair_set(int on);
#endif
