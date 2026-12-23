# Glass, glow and light rays

Everything on this page is new in r5.3.1-vmod. What *text*, *line* and *fixed* mean, and how the pictures were made, is in [Reading the pages](../tags.md#reading-the-pages). All tags are in the [list](../tags.md).

## Glass: `\glass`

`\blend(glass)\glass(strength[,highlight[,bevel[,body[,angle]]]])`, text

The line becomes glass: it bends the picture behind it and takes its colour from `\1c`. It needs `\blend(glass)`.

| Value | Default | Meaning |
|---|---|---|
| strength | 40 | how far the picture is bent |
| highlight | 0.5 | light on the edges that face the top left |
| bevel | 0 | width of the rounded edge |
| body | 0 | percent of the glass's own colour laid over what is seen through it |
| angle | 50 | how steep the bevel is, for glass that is lit by a [`\light`](3d.md#lights-light) |

<!-- shot: t=1 bg=photo -->
```ass
{\an5\pos(480,135)\fs150\bord0\1c&HFFF4E8&\blend(glass)\glass(30,0.6,8,12)}GLASS
```
![Letters of glass](../img/glass.png)

## Glow: `\bloom`

`\blend(bloom)\bloom(radius[,strength[,levels[,falloff]]])`, text

Draws only the glow of the line, which reaches far beyond the letters. It needs `\blend(bloom)`. Put the line itself above it.

| Value | Default | Meaning |
|---|---|---|
| radius | 2.5 | radius of the smallest glow; every level is twice as wide |
| strength | 1.6 | |
| levels | 5 | 1 to 8 (*fixed*) |
| falloff | 1 | weight of each wider level against the one before it |

<!-- shot: t=1 -->
```ass
{\an5\pos(480,135)\bord0\1c&HFF9030&\blend(bloom)\bloom(3,2.2,6)}Neon light
{\an5\pos(480,135)\bord0\1c&HFFF0E0&}Neon light
```
![Glowing letters](../img/bloom.png)

## Light rays: `\rays`

`\rays(length[,strength[,edge[,x,y]]])`, text

Rays of light stream out from the edges of the letters. `\rays` alone turns it off.

| Value | Default | Meaning |
|---|---|---|
| length | – | how far the rays reach |
| strength | 1 | |
| edge | 2 | width of the edge that shines; 0: the whole letter |
| x, y | the middle of the word | where the light is |

On a [`\3d`](3d.md#cards-and-the-camera-3d-camera) card with lights behind it, each light sends its own rays in its own colour.

<!-- shot: t=1 -->
```ass
{\an5\pos(480,150)\fs110\bord0\1c&H60B8FF&\rays(1.2,2.5,3,480,90)}SUNRISE
{\an5\pos(480,150)\fs110\bord0\1c&H201008&}SUNRISE
```
![Rays behind letters](../img/rays.png)

## Brighter than white: `\hdr`

`\hdr<g>`, text

The line shines `g` times as bright as the same colour normally does. 1 is the default. It shows in HDR renders and beside madVR in HDR; everywhere else it changes nothing. How to render HDR is on [its own page](../hdr.md).

`{\hdr4\1c&H60C0FF&}` – an orange glow four times as bright.
