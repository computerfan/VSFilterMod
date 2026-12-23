# Letters: size, place and outline

All tags are in the [list](../tags.md).

## Font scale

> Since r1.

`\fsc<scale>`

Similar to aggregate \fscx<scale>\fscy<scale>. Animatable by \t.

*Example*

`\fsc200` — make the text double size.

## Leading

> Since r1. *Changed in r5.3.1-vmod:* counts in script pixels, so it looks the same at any video size.

`\fsvp<leading>`

Changes text leading. Animatable by \t.

*Example*

`{\r\fsvp0}\fsvp0{\r\fsvp10}\fsvp10{\r\fsvp-10}\fsvp-10`

![fsvp example](https://mirrors.vmoe.info/vsfiltermod/doc/img/1.jpg)

`{\r\fsvp10}\fsvp10{\r\frz10}\frz10{\r\fsvp0}\fsvp0{\r\fsvp-10}\fsvp-10`

![fsvp example 2](https://mirrors.vmoe.info/vsfiltermod/doc/img/2.jpg)

## Indents

> Since r5.2.7b. *Changed in r5.3.1-vmod:* counts in script pixels.

`\fshp<indents>`

Change text indents. Behaviour like \fsvp, but spacing horizontally. Animatable by \t.

## Baseline obliquity

> Since r1.

 \frs<angle>

Character's baseline obliquity. Rotation anchor depends from style definition and \an tag. Animatable by \t.

*Example*

`{\frs90\frz-90}\frs90\frz-90`

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/3.jpg)

`{\frs45\frz-45\fsp5}\frs45\frz-45\fsp5`

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/4.jpg)

## Z coordinate

> Since r1. *Changed in r5.3.1-vmod:* counts in script pixels. On a [`\3d`](3d.md#cards-and-the-camera-3d-camera) line it is the depth in the scene.

`\z<arg>`

Sets z coordinate. It may be signified as a distance from screen to text. It's noticeable in case of using \frx and \fry tags. Animatable by \t.

*Example*

`{\z100\t(\z0\frx360)}a`

`{\z100\t(\z0\fry360)}a`

## Orthogonal projection

> Since r5.2.7b.

`\ortho0` - default perspective projection

`\ortho1` - orthogonal projection

*Example*

`{\ortho1\frx45\fry45\t(\fry405\fry360)}ortho1`

`{\ortho0\frx45\fry45\t(\fry405\fry360)}ortho0`

![ortho_sample](https://user-images.githubusercontent.com/6381290/179325347-0c06f903-36d2-44e4-a4d1-d2f3f26b1d97.gif)

## Distortion

> Since r1.

`\distort(u1,v1,u2,v2,u3,v3)`

Distorts text by moving corner pins to specifed relative coordinates. Animatable by \t.

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/5.jpg)

*Example*

```
{\distort(1,0,1.2,1,-0.2,1)}\distort(1,0,1.2,1,-0.2,1)
{\distort(1,-0.3,1,1.3,0,1)}\distort(1,-0.3,1,1.3,0,1)
{\distort(1,0,1.1,1,0.1,1)}\distort(1,0,1.1,1,0.1,1)
```

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/ce9b31019906.png)

## Boundaries deforming

> Since r1. *Changed in r5.3.1-vmod:* the value is in script pixels, where it was in eighths of a video pixel. The same number now moves the points 8 times as far: divide it by 8 for the old amount.

`\rnd<arg>`

`\rndx<arg>`

`\rndy<arg>`

`\rndz<arg>`

Moves border points on random number of pixels from (-arg,arg) interval in selected direction. Animatable by \t.

*Example*

```
{\r\rnd1}\rnd1{\r\rndx1}\rndx1{\r\rndy1}\rndy1{\r\rndz1}\rndz1
{\r\rnd3}\rnd3{\r\rndx3}\rndx3{\r\rndy3}\rndy3{\r\rndz3}\rndz3
{\r\rnd5}\rnd5{\r\rndx5}\rndx5{\r\rndy5}\rndy5{\r\rndz5}\rndz5
{\r\rnd10}\rnd10{\r\rndx10}\rndx10{\r\rndy10}\rndy10{\r\rndz10}\rndz10
{\r\rnd15}\rnd15{\r\rndx15}\rndx15{\r\rndy15}\rndy15{\r\rndz15}\rndz15
```

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/9.jpg)

## Seed for `\rnd`

`\rnds<seed>`

Another seed gives another shape. The number is hexadecimal. Since r1.

## Directional blur

> Since r5.2.7b. *Changed in r5.3.1-vmod:* scales with the video when the script has `ScaledBorderAndShadow: yes`, as `\blur` does.

`\xblur<arg>`

`\yblur<arg>`

Similar to \blur but only blurs in x or y direction. Animatable by \t.

*Example*

```
{\yblur20\bord0}\yblur20\bord0{\r\xblur20\bord0} \xblur20\bord0{\r\blur20\bord0} \blur20\bord0
{\yblur5\bord0}\yblur5\bord0{\r\xblur5\bord0} \xblur5\bord0{\r\blur5\bord0} \blur5\bord0
{\yblur2\bord0}\yblur2\bord0{\r\xblur2\bord0} \xblur2\bord0{\r\blur2\bord0} \blur2\bord0
```

![blur_sample](https://user-images.githubusercontent.com/6381290/179325320-a787db20-b13a-4137-8e53-96f71f83bf26.png)
