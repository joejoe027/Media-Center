unsigned long ticks = 0;
unsigned char ClockANI;                 /* Clock for Animation 150 ms         */


void SysTick_Handler (void) {           /* SysTick Interrupt Handler (10ms)   */
  ticks++;
	
	if (ticks == 15){
		  ticks       = 0;
      ClockANI    = 1;
	}
}
