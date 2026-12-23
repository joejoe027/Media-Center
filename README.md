# Embedded Media Center on the LPC1768

A media center written in C for the Keil MCB1700 board (ARM Cortex-M3). One joystick menu launches four applications on the 320 × 240 LCD: a photo gallery, a USB audio player, 2048 and a vertical shooter.

https://github.com/user-attachments/assets/3bb31b7d-4b97-49f1-beee-46b54e2fe0a8

## Highlights

- **Interrupt driven audio:** USB samples go into a circular buffer and a Timer0 interrupt sends them to the DAC, with volume set by the potentiometer through the ADC.
- **A shooter without a framebuffer:** only the areas that change are redrawn. A full screen buffer would have needed 153,600 bytes.
- **Fixed point movement and collision detection** with three difficulty levels.
- **2048 written from scratch** that redraws only the tiles that changed.

## The applications

<div align="center">

| Photo gallery | 2048 |
|---|---|
| <img src="docs/images/gallery.jpg" width="380" alt="Animated soccer photo gallery"> | <img src="docs/images/2048.jpg" width="380" alt="2048 puzzle"> |
| **1942 style shooter** | **Audio player** |
| <img src="docs/images/shooter.jpg" width="380" alt="Vertical shooter"> | <img src="docs/images/audio.jpg" width="380" alt="USB audio player"> |

</div>

## Controls

<div align="center">

| Where | Joystick | SELECT |
|---|---|---|
| Menu | Move the highlight | Open the application |
| Photo gallery | Left and right change player | Back to menu |
| Audio player | Not used | Stop audio |
| 2048 | Slide the tiles | Leave the game |
| Shooter | Move the plane (firing is automatic) | Start or leave |

</div>

## Known limitation

The audio player does not return to the menu. After shutting the audio down, `Audio_Run()` reaches a `while(1);` loop, so the board has to be reset.

## Repository layout

```
src/     Source files and the Keil project
docs/    Report, images and demo video
```

## Building

Open `src/Media Center.uvprojx` in Keil µVision, build, and download to an MCB1700 board.

## Credits

The LCD, USB, ADC and startup files are Keil, ARM and NXP library code, and keep their original copyright notices. The full write-up is in [docs/report.pdf](docs/report.pdf).
