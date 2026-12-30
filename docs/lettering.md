# Lettering

[Open the sample script](samples/lettering.ass) in a player or editor using this build of VSFilterMod. It runs for 20 seconds. The first four seconds show borders and a light sweep, followed by captions, a sticker and an extrusion, a pair of moving clips, and a staggered reveal.

![Five examples of animated lettering from the sample script](img/lettering.webp)

Lengths use script coordinates and times are in milliseconds from the start of the dialogue event. Colours use ASS order, `&HBBGGRR&` or `&HAABBGGRR&`. An alpha of `00` is opaque and `FF` is transparent. On HDR video a colour can also say [how bright it is](hdr.md#on-a-colour-), as `&HBBGGRR&@800`. A ring of `\mbord` that names no light has that of the border (`\3c`), a colour of the other tags that of the letters (`\1c`). The examples below use short names. Use [the full spelling](tags.md#the-full-form-vmoetag) in scripts for several renderers, as in `\~vmoe~shine(120,720)`. This keeps a player with no support for the tag from mistaking its first letters for another override.

## Borders

```ass
{\bord4\3c&H382423&\mbord(6,&HFFFFFF&,10,&HB0378E&)\mbsoft(0,3)}ON AIR
```

- `\mbord(width,colour,...)` adds one to four rings outside the usual border. Give each ring its own width (0 to 5000) and colour, starting at the inside. The example has a 4-unit dark outline, then 6 units of white and 10 of purple. The shadow is drawn once.
- `\mbsoft(s1,s2,s3,s4)` softens the transition into each added ring. Each value runs from 0 to 64. Omitted values are zero. Here the inside of the white ring stays sharp and the transition into purple softens. Use `\blur` for the outer edge.
- `\t` can change widths, colours and softness. Keep the same number of rings during a transition, or start with none and grow them from zero. `\mbsoft()` clears the softness. `\mbord()` clears both settings. A style reset (`\r`) also ends the added borders.

## Soft clips

```ass
{\clip(100,150,120,500)\clipblur(22)\t(100,1700,\clip(100,150,1180,500))}MAKE A WISH
```

`\clipblur(sigma)` feathers the edge of `\clip` or `\iclip`. The letters away from the edge stay sharp. It works with a rectangle, a vector or a vector moved by `\movevc`. Set it to zero for the usual hard edge. Positive values give the Gaussian sigma, scaled by the larger of the horizontal and vertical script scales and limited to 0.25 through 100 output pixels. The sigma can change in `\t`.

## Plates and pointers

```ass
{\an5\pos(320,316)\plate(40,24,60,&H7DDAFF&,5,&HC0F4FF&)\tail(134,488,64)\t(200,1760,\tail(505,488,64))}Ready?
```

`\plate(padX,padY,radius,fill,width,stroke,dx,dy,layout,tipX,tipY,base)` draws a rounded background. The defaults are 16 and 9 units of padding, a corner radius of 12, a translucent dark fill, a white stroke of width zero and no offset. `block` wraps the full caption. `lines` fits a plate to each line.

`\tail(x,y,base)` sets the pointer on an existing plate. The tip is a point in the script, so it can stay on the speaker while the caption moves. The base joins the nearest edge and defaults to 24 units. Use `\tail()` to remove the pointer. The last three arguments of `\plate` set the same values directly, with a default base of zero.

The plate lies in the plane of the letters. Turn the caption with `\frz`, `\frx` or `\fry`, or put it on a [`\3d` card](tags.md#cards-and-the-camera-3d-camera), and the plate turns with it, its padding, corners and offset measured on that plane. The tip of the pointer keeps its point in the script. What only bends the letters (`\fax`, `\fay`, `\distort`) leaves the plate straight. Where the words of a line are turned differently, the plate goes by the first.

![Four captions that are turned: a speech bubble with \frz, one on a \3d card, a marker stroke on two slanting lines, and a plate for each line in perspective](img/lettering-turned.png)

## Stickers and extrusion

```ass
{\bord6\sticker(13,28,&HFFFFFF&,6,&HA87AFF&,outline,1)}POP
{\bord6\extrude(-36,38,&HD9AD3C&,.36,outline)\t(180,1670,\extrude(36,38))}WOW
```

- `\sticker(width,join,fill,stroke,tint,source,soft)` adds a cutout behind the letters. Increase `join` to bridge gaps. The defaults give a white margin of 7, a join radius of 10, a dark purple stroke of width zero and no softening. `soft` goes from 0 to 64.
- `\extrude(dx,dy,tint,shade,source)` draws a solid side from the text to the offset. The default offset is (9,14), with a dark purple tint. `shade` sets how much the colour changes with depth, from 0 to 2, default 0.6.
- Both start at the outside of the text and its border (`outline`). Choose `body` for only the letter shapes.

## Light sweep

```ass
{\sweep(120,1600,169,-18,&H45FFFFFF&,outline,.68,2,280,twin)}LIVE
```

`\sweep(begin,duration,width,angle,tint,source,soft,passes,gap,profile)` sweeps a highlight across the text. It starts at 0 and takes 720 ms by default, with a width of 70, an angle of 16 degrees and translucent white light. Choose the `body` (default), `rim` or full `outline`. Softness ranges from 0 to 1, default 0.85. One pass is the default, with up to 64 passes and a default gap of 280 ms. `single` gives one band of light and `twin` adds a narrower one.

## Marker

```ass
{\marker(54,.83,22,&H8460F7&,7,19,4,200,590,right,line,600,.22)}One more\Nround!
```

`\marker(thickness,anchor,extend,ink,rise,slant,rough,begin,duration,direction,layout,delay,grain)` draws a highlighter stroke behind the text. The default stroke is 36 units thick and yellow, centred 82% of the way down each line, with an extra 18 units at the ends. The default rise, slant and roughness are 6, 12 and 2.

By default the stroke starts at 0 and takes 340 ms. Use zero duration for an immediate stroke. The direction can be `right` (default), `left` or `center`. Use `line` to mark each row with an optional delay between starts, or `block` to mark the whole caption. Delay defaults to zero. Grain runs from 0 to 1, default 0.15.

The stroke lies in the plane of the letters and turns with them, as a [plate](#plates-and-pointers) does.

## Combining layers

The plate, sticker, extrusion, sweep and marker share the eight layer slots with [layers defined by the script](made-tags.md). Calling a preset again replaces its settings. Empty parentheses remove it. Give it a starting value before using `\t` to change its dimensions or colours. In a transform, leave timing, pass counts and named choices unchanged. Use a fade on the event to fade its layers together. For more than 128 lines, the plate and marker use the whole block.

## Staggered letters

```ass
{\stagger(pop,52,355,42,70,center,in)\stagger(left,66,360,92,2810,reverse,out)}One more\Nround!
```

`\stagger(mode,delay,duration,distance,begin,order,direction)` gives letters separate start times without changing the line breaks. The defaults are `pop,60,280,14,0,forward,in`.

- Modes are `pop`, `rise`, `drop`, `left`, `right`, `type` and `wave`. `type` switches each letter at its start time. `wave` moves the letters while keeping them visible.
- `forward` follows the text, `reverse` starts at the end, `center` works outwards and `edges` works inwards. Each successive step starts one `delay` later.
- Give the event one `in` and one `out`. Each has its own start time. A later setting in the same direction replaces the previous one. `\stagger()` clears both. This tag supplies its own timing and is used outside `\t`.
- Spaces take no step. Combining marks and joined emoji travel together. Runs in scripts that need contextual forms may move as a unit. Vertical text and drawing commands keep their usual outlines.
