#ifndef MATRIX_H
#define MATRIX_H

#include <stdint.h>

#define MATRIX_WIDTH   16U
#define MATRIX_HEIGHT  16U
#define MATRIX_PIXELS  (MATRIX_WIDTH * MATRIX_HEIGHT)

/* Global 16x16 RGB888 framebuffer (row-major: index = y * 16 + x) */
extern uint8_t g_framebuffer[MATRIX_PIXELS][3];

void matrix_init(void);
void matrix_set_power(uint8_t on);
void matrix_set_brightness(uint8_t percent);
void matrix_set_rotation(uint8_t rot);
void matrix_set_gain(uint16_t gain);

void matrix_clear(void);
void matrix_fill_rgb(uint8_t r, uint8_t g, uint8_t b);
void matrix_set_pixel(uint8_t x, uint8_t y, uint8_t r, uint8_t g, uint8_t b);

/* Shifts out the current framebuffer to the SM16380SC drivers and queues VSYNC. */
void matrix_push_frame(void);

#endif /* MATRIX_H */
