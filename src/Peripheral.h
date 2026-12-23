#include <LPC17xx.H>

#define KBD_SELECT 0x01
#define KBD_UP 0x08
#define KBD_RIGHT 0x10
#define KBD_DOWN 0x20
#define KBD_LEFT 0x40

extern void Joystick_Init (void);
extern uint32_t read_Joystick_state(void);