/*
 * cycle.h
 *
 *  Created on: Sep 18, 2026
 *      Author: Louis
 */

#ifndef INC_CYCLE_H_
#define INC_CYCLE_H_

typedef enum
{
  RGB_LED_OFF = 0,
  RGB_LED_RED = (1 << 0),
  RGB_LED_GREEN = (1 << 1),
  RGB_LED_BLUE = (1 << 2),
  RGB_LED_YELLOW = RGB_LED_RED | RGB_LED_GREEN,
  RGB_LED_CYAN = RGB_LED_GREEN | RGB_LED_BLUE,
  RGB_LED_MAGENTA = RGB_LED_BLUE | RGB_LED_RED,
  RGB_LED_WHITE = RGB_LED_RED | RGB_LED_GREEN | RGB_LED_BLUE
} led_colour_t;

typedef struct
{
  uint32_t duration;
  led_colour_t colour;
} led_phase_t;

typedef struct
{
  int group_id;
  uint32_t next_wakeup;
  uint32_t next_phase;
  uint32_t phase_count;
  const led_phase_t *const phase_sequence;
} led_cycle_t;

#define SEQUENCE_LENGTH(s) (sizeof(s) / sizeof(led_phase_t))
#define CYCLE_DEFINITION(s) { \
        .next_wakeup = 0, \
        .next_phase = 0, \
        .phase_count = SEQUENCE_LENGTH(s), \
        .phase_sequence = s \
}

#define NUM_LED_GROUPS 10
#define TICKS_PER_TIME_UNIT 25

#endif /* INC_CYCLE_H_ */
