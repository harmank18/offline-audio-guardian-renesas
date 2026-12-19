#ifndef BOARD_CFG_H
#define BOARD_CFG_H

// QuickConnect BGK-RA6E2 board. Peripheral instance names must match what you
// type in the FSP configurator (see README). Pins are chosen there too, except
// the plain GPIOs below.
#include "hal_data.h"

// user switch S1 is on P304 (QuickConnect kit manual, section 10.3.2.2)
#define PIN_USER_SW        BSP_IO_PORT_03_PIN_04
#define USER_SW_ACTIVE     BSP_IO_LEVEL_LOW      // flip if the button reads backwards

// optional outputs, set to 1 once you have picked a free pin for them
#define HAS_BUZZER         0
#define PIN_BUZZER         BSP_IO_PORT_00_PIN_00  // active buzzer (on/off), put a real pin here

#define HAS_STATUS_LED     0
#define PIN_STATUS_LED     BSP_IO_PORT_00_PIN_00  // one of the user LEDs, check the silkscreen

#endif
