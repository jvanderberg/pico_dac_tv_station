# Pirate Pi Pico TV station on channel 2

This project uses a Raspberry Pi Pico and an R-2R DAC to generate high frequency TV signals compatible with black and white displays (should work on color, though it will show black and white).

Select BASE_PIN as your LSB (least significant bit), and the MSB should be BASE_PIN + 8. Wire your R2R dac to this range of GPIO pins.

It has three modes
MODE_DOOM Display the DOOM splash screen in gray scale
MODE_BOUNCE Display a screen saver bounding logo
MODE_PONG One or two player pong, using a variable resistor as a 'paddle'

## R2R DAC Ladder

I use the [Bournes
4310R-R2R-102](https://www.mouser.com/ProductDetail/Bourns/4310R-R2R-102?qs=ti0co70x5DSPl2HS5sX%252B3A%3D%3D&srsltid=AfmBOorSxPF-ga_wRNfuIj7D_fiogMa9FJ9P8adYRVjEMQbmI8hFbfLk) R2R DAC Ladder. This is a lower impedance module which helps with amplitude at higher frequencies. The center 8 pins need to be connected in sequence to the selected GPIO pins, with the MSB going to pin 2 of the ladder.

Pin 10 goes to ground, pin 1 outputs the analog wave form.

As the code exists right now, you wire
Ground -> Pin 10
GPIO 1 -> Pin 9
GPIO 2 -> Pin 8
GPIO 3 -> Pin 7
GPIO 4 -> Pin 6
GPIO 5 -> Pin 5
GPIO 6 -> Pin 4
GPIO 7 -> Pin 3
GPIO 8 -> Pin 2
Output -> Pin 1

You can try to wire up a capacitor to ground on the output pin to AC couple the output, but in my experience it didn't seem to matter much for a small radius broadcast.

## Viewing the output

Tune a TV to channel 2, turn down the volume as there's no audio output. If the signal isn't centered properly you can adjust the VIEW_W, VIEW_H, VIEW_X, VIEW_Y constants at the top of the program. I left them configured for the poorly calibrated Sony Watchman I used, likely they will need adjustment.

## Compiling

Install the C/C++ SDK for the raspberry pi pico. I also use the VS Code plugins to make the process of compiling and flashing easier.

## Playing Pong

Wire up a variable resistors with the center tap connected to GPIO PONG_ADC0_GPIO (this can be any ADC capable pin), and the high connected to 3v3, and the low connected to ground. Enabled MODE_PONG, recompile and load the program. You won't beat the machine. Two player mode should work if you enable the compiler flags, but I have not tested it.

## Upload your own screen saver

You need to create your image as a png, keep it pretty small and simple, with a few colors. It does support transparency. Please note that full black is not supported, transparent portions of the image are converted to full black, which the image blitter interprets as transparent, so any black portions of your image will end up transparent. Just chose a dark gray instead.

Run

`src tools/png_to_4bpp.py input.png --out image_4bpp.c --var image_4bpp`

This will out a c file containing an array with your image in it. Extract the image array and replace tiny_sd's definition in images.c and adjust the width/height in images.h

Recompile the program using 'MODE_BOUNCE'

## 'Running' DOOM

Just compile with MODE_DOOM, and see how long you can get your friends to wait for DOOM to boot.

```

```
