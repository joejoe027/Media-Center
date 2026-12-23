#include <LPC17xx.H>
#include "Peripheral.h"

void Joystick_Init (void) {
	// Enable Power to the GPIO Block
	LPC_SC->PCONP |= (1 << 15); 
	// Configure pins as GPIO
	LPC_PINCON->PINSEL3 &= ~((3<<8)|(3<<14)|(3<<16)|(3<<18)|(3<<20)); //P1.20,P1.23,P1.24,P1.25,P1.26
	// Set pins as input for joystick
	LPC_GPIO1->FIODIR &= ~((1<<20)|(1<<23)|(1<<24)|(1<<25)|(1<<26)); //P1.20,P1.23,P1.24,P1.25,P1.26 are now inputs
}

uint32_t read_Joystick_state(){
	return (~(LPC_GPIO1->FIOPIN >> 20) & 0x79);
}