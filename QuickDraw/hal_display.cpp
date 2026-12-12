/*
 * hal_display.cpp - thin wrapper: the LiquidCrystal_I2C library is C++,
 * so this file gives the rest of the (C) program a plain C interface.
 *
 * Saving work: every character sent costs several I2C transfers, so the
 * module keeps a copy of what is on the screen and sends only differences.
 */
#include <Arduino.h>
#include <string.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include "config.h"
#include "hal_display.h"

static LiquidCrystal_I2C s_lcd(LCD_I2C_ADDR, LCD_COLS, LCD_ROWS);

static char s_wanted[LCD_ROWS][LCD_COLS];   /* what the game wants to show */
static char s_shown[LCD_ROWS][LCD_COLS];    /* what the LCD shows now       */
static bool s_backlight_on;

void hal_display_init(void)
{
    /* Without a timeout, a missing or badly wired LCD freezes the whole
     * board inside the I2C library. With it, the game runs without a screen. */
    Wire.begin();
    Wire.setWireTimeout(LCD_I2C_TIMEOUT_US, true);

    s_lcd.init();                 /* also clears the screen */
    s_lcd.backlight();
    s_backlight_on = true;

    memset(s_wanted, ' ', sizeof s_wanted);
    memset(s_shown,  ' ', sizeof s_shown);
}

void hal_display_set_line(uint8_t row, const char *text)
{
    if (row >= LCD_ROWS) {
        return;
    }

    uint8_t col = 0;
    while (col < LCD_COLS && text[col] != '\0') {
        s_wanted[row][col] = text[col];
        col++;
    }
    while (col < LCD_COLS) {
        s_wanted[row][col] = ' ';
        col++;
    }
}

void hal_display_refresh(void)
{
    for (uint8_t row = 0; row < LCD_ROWS; row++) {
        bool cursor_in_place = false;

        for (uint8_t col = 0; col < LCD_COLS; col++) {
            if (s_wanted[row][col] == s_shown[row][col]) {
                cursor_in_place = false;
                continue;
            }
            if (!cursor_in_place) {
                s_lcd.setCursor(col, row);
                cursor_in_place = true;   /* the LCD moves the cursor right by itself */
            }
            s_lcd.write((uint8_t)s_wanted[row][col]);
            s_shown[row][col] = s_wanted[row][col];
        }
    }
}

void hal_display_backlight(bool on)
{
    if (on == s_backlight_on) {
        return;
    }
    if (on) {
        s_lcd.backlight();
    } else {
        s_lcd.noBacklight();
    }
    s_backlight_on = on;
}
