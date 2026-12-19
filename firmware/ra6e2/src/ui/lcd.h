#ifndef LCD_H
#define LCD_H

// 1.3" 128x64 I2C OLED (4 pins: GND VCC SCK SDA). Text is 5x7 drawn double height,
// 2 rows x 16 chars. Lowercase shows as uppercase.
#define LCD_COLS 16
#define LCD_ROWS 2

// Controller on the OLED board: 1 = SSD1306 (what this board turned out to be), 0 = SH1106
#define OLED_SSD1306 0
// SH1106 has 132-column RAM with the picture starting at column 2; SSD1306 starts at 0
#if OLED_SSD1306
#define OLED_COL_OFFSET 0
#else
#define OLED_COL_OFFSET 2
#endif

int  lcd_init(void);                          // 0 = ok
void lcd_clear(void);
void lcd_print(unsigned row, const char *s);  // writes one row, padded/cut to LCD_COLS

#endif
