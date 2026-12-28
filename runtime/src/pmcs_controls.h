#pragma once
namespace pmcs {
bool help_visible();
bool cursor(float& x,float& y,bool& down);
void reset_shop_input();
void reset_controls();
bool sell_input(unsigned status, bool touch);
bool shop_input(unsigned status);
bool shop_focus(float& x,float& y,float& width,float& height);
int menu_key();
void set_menu_key(int key);
}
