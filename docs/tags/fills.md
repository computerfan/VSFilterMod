# Fills: gradients, images and patterns

What *text*, *line* and *fixed* mean, and how the pictures were made, is in [Reading the pages](../tags.md#reading-the-pages). All tags are in the [list](../tags.md).

## Gradients

> Since r1. `$` is 1 to 4, as for `\$c`. *Changed in r5:* `\r` also resets the gradient. *Changed in r5.2.7b:* the part of a border under the letters is not drawn when `\3va` is used.

`\$vc(left-top-color,right-top-color,left-bottom-color,right-bottom-color)`

`\$va(left-top-transparency,right-top-transparency,left-bottom-transparency,right-bottom-transparency)`

Creates gradients by using anchor colors or opacity levels. May be slow. Animatable by \t.

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/6e0b6374e7f9.png)

*Example*

```
{\1vc(&H00FFFF&,&HFFFF00&,&HFF00FF&,&H000000&)}\1vc(&H00FFFF&,&HFFFF00&,&HFF00FF&,&H000000&)
{\1vc(&H00FFFF&,&H000000&,&H00FFFF&,&H000000&)}\1vc(&H00FFFF&,&H000000&,&H00FFFF&,&H000000&)
{\1vc(&HFFFFFF&,&HFFFFFF&,&H000000&,&H000000&)}\1vc(&HFFFFFF&,&HFFFFFF&,&H000000&,&H000000&)
{\1vc(&H0000FF&,&H000000&,&H000000&,&H0000FF&)}\1vc(&H0000FF&,&H000000&,&H000000&,&H0000FF&)
{\3va(&HFF&,&HFF&,&H00&,&H00&)}\3va(&HFF&,&HFF&,&H00&,&H00&)
{\3va(&HFF&,&H00&,&HFF&,&H00&)}\3va(&HFF&,&H00&,&HFF&,&H00&)
```

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/fff25b6247fd.png)

## Images instead of color fills

> Since r1. *Changed in r5:* absolute paths and file names in any language. *Changed in r5.3.1-vmod:* [turns and scales](#turning-and-scaling-an-image), counts in script pixels, looks beside the script first, and opens no files on a network (`\\server\...`).

`\$img(path_to_png_file[,xoffset,yoffset])`

Replaces color fill with repeated image pattern. Parameters are slashed (/) path to image and optional fill's base offset. Path may be relative to current subtitle file location. First VSFilterMod loads attached images and if fails trys to find them localy. VSFilterMod supports only 24 or 32 bit truecolor pngs with or without transparency channel. Offset is animatable by \t. Note that \be and \blur tag will not blur image but only mask which is used to place fill.

*Example*
 
![](https://mirrors.vmoe.info/vsfiltermod/doc/img/13.jpg)
 
![](https://mirrors.vmoe.info/vsfiltermod/doc/img/12.png)
and`{\3vc(&HFF00FF&,&HFFFF00&,&H00FFFF&,&HFFFFFF&)\1img(Z:/subs/as.png,0,0)\pos(300,250)\bord10\p1}m -150 0 b -150 -80 -80 -150 0 -150 80 -150 150 -80 150 -1 150 80 80 150 4 150 -80 150 -150 80 -150 0{\p0}`

## Turning and scaling an image

> Since r5.3.1-vmod.

`\$img(file[,x,y[,angle[,xscale[,yscale]]]])`, text

| Value | Default | Meaning |
|---|---|---|
| x, y | 0, 0 | moves the image left and down, in whole pixels |
| angle | 0 | turns it counter-clockwise |
| xscale, yscale | 100 | size in percent; `yscale` is the same as `xscale` if left out |

At 100 percent, one pixel of the image is one script pixel.

## Moving pattern: `\$noise`

> Since r5.3.1-vmod.

`\$noise(scale,speed,octaves,seed,warp,contrast,screen,type,angle,stretch,offset)`, text

Fills with a pattern that moves by itself. `$` is 1 to 4, as for `\$c`. Give as many values as you need from the left, and 2 to 8 colours `&HBBGGRR&` or `&HAABBGGRR&` anywhere among them. Without colours it runs from black to white.

| Value | Default | Meaning |
|---|---|---|
| scale | 48 | size of the pattern; for a band, its width |
| speed | 0.5 | how fast it changes (*fixed*) |
| octaves | 3 | 1 to 6, more gives finer detail (*fixed*) |
| seed | 0 | another number gives another pattern (*fixed*) |
| warp | 0 | how much the pattern is bent; 1 looks like marble |
| contrast | 1 | |
| screen | 0 | 0: every word has its own pattern; 1: one pattern over the whole picture (*fixed*) |
| type | 0 | 0 clouds, 1 veins, 2 one band of light (*fixed*) |
| angle | 0 | turns the pattern |
| stretch | 100 | percent, longer in one direction |
| offset | 0 | moves the pattern |

<!-- shot: t=1 -->
```ass
{\an5\pos(180,135)\1noise(60,0.4,3,1,0,1.6,&H8040FF&,&HFFC060&,&HF8F0FF&)}Cloud
{\an5\pos(500,135)\1noise(70,0.4,4,2,0.8,1.4,0,1,&H301008&,&HF0A040&,&HFFFFFF&)}Vein
{\an5\pos(790,135)\1noise(70,0,3,0,0,1,0,2,20,&HB08050&,&HFFFFFF&,&HB08050&)}Band
```
![The three types of noise](../img/noise.png)

To let a band of light sweep over the text once, set `speed` to 0 and animate `offset`.

## Soft matte: `\mask`

> Since r5.3.1-vmod.

`\mask(black,white,gamma,scale,speed,octaves,seed,warp,type,angle,stretch,offset,chan,screen)`, text

Multiplies the opacity by a pattern, for the letters, their border and their shadow alike. Where the pattern is darker than `black` the line is gone, where it is lighter than `white` it is whole. It is good for [dissolving](#dissolve), for [soft wipes](#soft-wipe) and for [rough texture](#texture). `\mask` alone turns it off.

| Value | Default | Meaning |
|---|---|---|
| black, white | 0.3, 0.7 | where the line is gone and where it is whole, on the pattern's scale from 0 to 1; `black` above `white` turns the matte around |
| gamma | 1 | |
| scale, speed, octaves, seed, warp, type, angle, stretch, offset | 60, 0.6, 4, 0, 0.8, 0, 0, 100, 0 | as for `\$noise` |
| chan | 0 | 1: colours the text with a pattern of its own for red, green and blue instead (*fixed*) |
| screen | 1 | as for `\$noise` (*fixed*) |

### Dissolve

Raise `black` and `white` together, from below the pattern to above it. `scale` is the size of the patches.

<!-- shot: t=0,0.8,1.4 w=470 h=270 -->
```ass
{\an5\pos(235,135)\fs84\mask(-0.2,0,1,30)\t(0,2000,\mask(1,1.2,1,30))}Dissolve
```
![A line that dissolves](../img/mask.png)

Most of the line goes in the middle of that time, as the pattern is seldom very dark or very light. The tag `\~my~dissolve` in the [samples](../samples/README.md) goes evenly from 0 to 100 percent, and its edge can glow like burning paper.

### Soft wipe

`type` 2 is a single step from dark to light. With `black` 1 and `white` 0 the line is there on the left of it and gone on the right. `offset` is where the step is, counted from the left of the picture, and `scale` how wide and soft it is. `speed` is 0, so that only `offset` moves it. `angle` turns it, for a wipe in another direction.

<!-- shot: t=0.5,1,1.5 w=470 h=270 -->
```ass
{\an5\pos(235,135)\fs84\mask(1,0,1,80,0,1,0,0,2,0,100,30)\t(0,2000,\mask(1,0,1,80,0,1,0,0,2,0,100,440))}Soft wipe
```
![A line that a soft edge uncovers](../img/mask-wipe.png)

### Texture

A small `scale` and `speed` 0 give the letters a rough surface that stands still.

<!-- shot: t=1 -->
```ass
{\an5\pos(240,135)\bord0\mask(0.2,0.55,1,7,0,1,8,0)}Grain
{\an5\pos(720,135)\bord0\mask(0.35,0.6,1,30,0,4,3,0,0,0,600)}Brush
```
![Letters with a grainy and a brushed surface](../img/mask-texture.png)
