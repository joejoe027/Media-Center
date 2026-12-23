/*****************************************************************************/
/* USB Audio mode for LPC1768 / MCB1700                                      */
/* Callable from the main menu as Audio_Run().                               */
/* Does not define main(); the launcher retains ownership of main().         */
/*****************************************************************************/
#include "LPC17xx.h"
#include "type.h"

#include "usb.h"
#include "usbcfg.h"
#include "usbhw.h"
#include "usbcore.h"
#include "usbaudio.h"

#include "GLCD.h"
#include "Peripheral.h"

extern void SystemClockUpdate(void);
extern uint32_t SystemFrequency;
extern const unsigned char audio[];

uint8_t Mute;
uint32_t Volume;

#if USB_DMA
uint32_t *InfoBuf = (uint32_t *)(DMA_BUF_ADR);
short *DataBuf = (short *)(DMA_BUF_ADR + 4 * P_C);
#else
uint32_t InfoBuf[P_C];
short DataBuf[B_S];
#endif

uint16_t DataOut;
uint16_t DataIn;

uint8_t DataRun;
uint16_t PotVal;
uint32_t VUM;
uint32_t Tick;


void get_potval(void)
{
    uint32_t val;

    LPC_ADC->CR |= 0x01000000;

    do {
        val = LPC_ADC->GDR;
    } while ((val & 0x80000000) == 0);

    LPC_ADC->CR &= ~0x01000000;

    PotVal = ((val >> 8) & 0xF8) +
             ((val >> 7) & 0x08);
}


void TIMER0_IRQHandler(void)
{
    long val;
    uint32_t cnt;

    if (DataRun) {
        val = DataBuf[DataOut];

        cnt = (DataIn - DataOut) & (B_S - 1);

        if (cnt == (B_S - P_C * P_S)) {
            DataOut++;
        }

        if (cnt > (P_C * P_S)) {
            DataOut++;
        }

        DataOut &= B_S - 1;

        if (val < 0) {
            VUM -= val;
        } else {
            VUM += val;
        }

        val *= Volume;
        val >>= 16;
        val += 0x8000;
        val &= 0xFFFF;
    } else {
        val = 0x8000;
    }

    if (Mute) {
        val = 0x8000;
    }

    LPC_DAC->CR = val & 0xFFC0;

    if ((Tick++ & 0x03FF) == 0) {
        get_potval();

        if (VolCur == 0x8000) {
            Volume = 0;
        } else {
            Volume = VolCur * PotVal;
        }

        val = VUM >> 20;
        VUM = 0;

        if (val > 7) {
            val = 7;
        }
    }

    LPC_TIM0->IR = 1;
}


/* Wait until SELECT is released. This is used both when entering and exiting
   the mode so the menu's SELECT press cannot immediately close the audio. */
static void wait_for_select_release(void)
{
    while (read_Joystick_state() & KBD_SELECT) {
        /* Wait for button release. */
    }
}


/* Wait for a fresh SELECT press, then its release. */
static void wait_for_exit_select(void)
{
    while (!(read_Joystick_state() & KBD_SELECT)) {
        /* Audio playback continues in TIMER0_IRQHandler. */
    }

    wait_for_select_release();
}


void Audio_Run(void)
{
    volatile uint32_t pclkdiv;
    volatile uint32_t pclk;

    /*
     * The menu enters this function using SELECT. Wait for that original
     * press to be released before accepting SELECT as the exit command.
     */
    wait_for_select_release();

    /* Reset software state so a second visit starts unmuted and clean. */
    Mute = 0;
    Volume = 0;
    DataRun = 0;
    DataOut = 0;
    DataIn = 0;
    PotVal = 0;
    VUM = 0;
    Tick = 0;

    /* Initialize LCD screen. */
    GLCD_Init();
    GLCD_Clear(Black);
    GLCD_SetBackColor(Black);

    GLCD_SetTextColor(Cyan);
    GLCD_DisplayString(0, 4, 1, (unsigned char *)"AUDIO PLAYER");

    GLCD_SetTextColor(White);
    GLCD_DisplayString(1, 0, 1, (unsigned char *)"--------------------");

    GLCD_Bitmap(80, 48, 160, 120, (unsigned char *)audio);

    GLCD_SetTextColor(Yellow);
    GLCD_DisplayString(7, 3, 1, (unsigned char *)"PLAY ANY AUDIO");

    GLCD_SetTextColor(Green);
    GLCD_DisplayString(8, 1, 1, (unsigned char *)"PLAY YOUR FAVORITE");
    GLCD_DisplayString(9, 2, 1, (unsigned char *)"SELECT: EXIT AUDIO");

    /* Update system clock information used to calculate Timer0's PCLK. */
    SystemClockUpdate();

    /* Configure ADC and DAC pins. */
    LPC_PINCON->PINSEL1 &= ~((0x03 << 18) | (0x03 << 20));
    LPC_PINCON->PINSEL1 |= ((0x01 << 18) | (0x02 << 20));

    /* Enable ADC peripheral. */
    LPC_SC->PCONP |= (1 << 12);
    LPC_ADC->CR = 0x00200E04;
    LPC_DAC->CR = 0x00008000;

    /* Stop and reset Timer0 before configuring it. */
    LPC_TIM0->TCR = 0;
    LPC_TIM0->TC = 0;
    LPC_TIM0->PC = 0;
    LPC_TIM0->IR = 0xFF;

    /* Determine Timer0 peripheral clock. */
    pclkdiv = (LPC_SC->PCLKSEL0 >> 2) & 0x03;

    switch (pclkdiv) {
        case 0:
            pclk = SystemFrequency / 4;
            break;
        case 1:
            pclk = SystemFrequency;
            break;
        case 2:
            pclk = SystemFrequency / 2;
            break;
        case 3:
            pclk = SystemFrequency / 8;
            break;
        default:
            pclk = SystemFrequency / 4;
            break;
    }

    /* Configure Timer0 for the USB audio sample rate. */
    LPC_TIM0->MR0 = pclk / DATA_FREQ - 1;
    LPC_TIM0->MCR = 3;

    NVIC_DisableIRQ(TIMER0_IRQn);
    NVIC_ClearPendingIRQ(TIMER0_IRQn);
    NVIC_EnableIRQ(TIMER0_IRQn);
    LPC_TIM0->TCR = 1;

    /* Initialize USB audio and connect to the USB host. */
    USB_Init();
    USB_Connect(TRUE);

    /*
     * USB audio data is delivered by the USB stack. Timer0 outputs samples
     * through the DAC. Wait for a NEW SELECT press to return to the menu.
     */
    wait_for_exit_select();

    /* Stop sample output and disconnect before returning to the launcher. */
    DataRun = 0;
    Mute = 1;
    LPC_TIM0->TCR = 0;
    NVIC_DisableIRQ(TIMER0_IRQn);
    NVIC_ClearPendingIRQ(TIMER0_IRQn);
    LPC_DAC->CR = 0x00008000;
    USB_Connect(FALSE);

    /* Keep SELECT from being interpreted as a menu selection on return. */
    wait_for_select_release();
		
		while(1);
}