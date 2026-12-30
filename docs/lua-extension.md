# Lua extension, and moving from it

> Only in r5.2.7b. *Removed in r5.3.1-vmod:* the filter reads no Lua scripts any more. In their place a script can bring [tags of its own](made-tags.md).

This page first says how to write a Lua effect as such a tag. After that comes the page on [the Lua extension of r5.2.7b](#the-lua-extension-of-r527b), for those who stay with that version.

## Moving a Lua effect to the new tags

A Lua effect was a file beside the script. It did not go where the script went, and it was a whole program: it could open files and start other programs on the computer of whoever played the subtitle. The new tags are formulas in the script's header. They go wherever the script goes, they can only calculate a picture, and they draw the same on every computer.

[Tags a script brings itself](made-tags.md) describes them in full. Here is what each part of a Lua effect becomes.

### Steps

1. Take `Lua:` and `LuaLog:` out of `[Script Info]`, and put `VmoeASS: 1.1` there.
2. For each function that was used as a tag, write a `vmoe tag` line: what the tag works on, and its values.
3. Write what the function calculated as `vmoe formula` lines. A formula has no loop over pixels or points. It is the answer for one pixel, and the filter asks it for every pixel.
4. In the lines, write `\~my~name(...)` where `\name(...)` or `\lua(name,...)` was.

### What becomes what

| In Lua | Now |
|---|---|
| `Lua: effect.lua` in the header | `VmoeASS: 1.1`, and the code as `vmoe tag` and `vmoe formula` lines in the header |
| `LuaLog: log.txt` | nothing to set. A tag with a mistake is off, and DirectShow players show the reason when the script is opened |
| `init()` | nothing: there is nothing to prepare |
| `\name(args)`, `\lua(name,args)` | `\~my~name(args)`, always with brackets |
| the arguments, which came as strings | values with a name, a default and a range: numbers and colours, at most 16 |
| `line.time`, `line.length` | `t`, `dur` |
| `line.start`, `line.end` | `now - t`, `now - t + dur` |
| `line.animate` inside `\t` | the values animate in `\t` by themselves: `\t(0,500,\~my~name(20))` |
| `renderer`: a function that paints the pixels with `rend:mix` | [`on fill`](#a-colorizer-becomes-a-fill): the formula gives the colour of a pixel. `on fill 3` is the border, `on fill 4` the shadow |
| `line.c1` and `line.a1` in that function | `out` as it is at the start: the colour and opacity the letters have |
| `rend:get(x, y)` | `body(x,y)`: how much the letters cover there. `video(x,y)`: the video there |
| a colour as `0xRRGGBB` | a colour as in ASS, `&HBBGGRR&`, with the parts `c.r`, `c.g`, `c.b` from 0 to 1 |
| `aftertransform`, `beforetransform`, `customtransform`: a function that moves each point | [`on shape`](#a-function-that-moves-points-becomes-a-shape): the formula reads the letters from another place |
| `style.frz`, `fscx`, `fscy`, `fax`, `fay` from code | [`on shape`](#style-values-from-code) too, or the ordinary tags in `\t` |
| `style.c1` to `c4`, `a1` to `a4` from code | `on fill`, `on fill 3`, `on fill 4` |
| `line.pos.x`, `line.pos.y` in fractions of a pixel | `x`, `y` in script pixels; `bx`, `by` from the word's corner |
| `line.user`, the table that keeps data from call to call | the tag's values. A formula keeps nothing: each frame is calculated from the time and the values alone. What has to go on from its last state is a [sim](made-tags.md#simulations) or [particles](made-tags.md#particles-tags-with-a-program) |
| `math.sin`, `math.cos` in radians | `sin`, `cos` in degrees |
| `math.random` | `rand(a,b,c)` and `noise(x,y,z,octaves)`. The same numbers always give the same result, so a frame looks the same each time it is drawn |

### A colorizer becomes a fill

In Lua a function painted every pixel of every layer itself:

```lua
function stripes(line, width)
    return { renderer = "paint", user = { time = line.time, width = tonumber(width) } }
end
function paint(line, rend)
    local u = line.user
    for y = 0, line.height - 1 do
        for x = 0, line.width - 1 do
            local c = line.c1
            if line.layer == 1 and (x + y + u.time / 10) % (2 * u.width) < u.width then c = 0x40A0FF end
            rend:mix(x, y, c, 255)
        end
    end
end
```

`{\stripes(12)}Stripes`

Now the formula is the colour of one pixel. `out` begins as the colour the letters have, and stays so where the formula does not change it. The border and the shadow are left alone:

```ass
vmoe tag my~stripes: on fill; band = 12 in 1..1000; tint = &HFFA040&
vmoe formula my~stripes: out = (bx + by + t / 10) % (2 * band) < band ? rgba(tint.r, tint.g, tint.b, out.a) : out
```

`{\~my~stripes(12)}Stripes`

### A function that moves points becomes a shape

In Lua a function got every point of the outline and gave back its new place:

```lua
function wave(line, height)
    return { aftertransform = "bend", user = { time = line.time, height = tonumber(height) } }
end
function bend(line)
    local u = line.user
    local turn = line.pos.x / 64 / 120 + u.time / 1000
    return { x = line.pos.x, y = line.pos.y + 64 * u.height * math.sin(turn * 2 * math.pi) }
end
```

`{\wave(10)}Waving text`

A shape formula goes the other way. It is asked about a place and says how much of the letters is there, so it reads the letters, with `body`, from where that place came from. Lua moved a point down by some pixels; the formula looks that many pixels higher:

```ass
vmoe tag my~wave: on shape; reach = swing; swing = 10 in 0..200; span = 120 in 1..5000
vmoe formula my~wave: out = body(x, y - swing * sin((bx / span + t / 1000) * 360))
```

`{\~my~wave(10)}Waving text`

`reach` says how far beyond the word the letters may get. The border and the shadow follow the new outline.

### Style values from code

In Lua a tag could give back style values, such as a turn that swings:

```lua
function sway(line, angle)
    return { style = { frz = tonumber(angle) * math.sin(line.time / 1000 * 2 * math.pi) } }
end
```

`{\org(480,330)\sway(8)}Swaying text`

A formula cannot set a style value. But a turn, a scale or a shear is a shape as well: read the letters from where the turn brings them.

```ass
vmoe tag my~sway: on shape; reach = 300; angle = 8 in -90..90; cx = 0; cy = 0
vmoe formula my~sway: a = angle * sin(t / 1000 * 360); dx = x - cx; dy = y - cy
vmoe formula my~sway: out = body(cx + dx * cos(a) - dy * sin(a), cy + dx * sin(a) + dy * cos(a))
```

`{\~my~sway(8,480,330)}Swaying text`

`cx` and `cy` are the point to turn about, as in `\org`. Where an ordinary tag in `\t` can do the same, use that: it is quicker.

![Striped letters, letters on a wave and letters that sway](img/from-lua.png)

The three lines, drawn from the formulas. In r5.2.7b the Lua functions give the same effects.

### What has no counterpart

- **Other style values from code:** font size, bold, italic, spacing, `\blur`, `\be`, the sizes of border and shadow, `\pos` and `\org`. Animate them with `\t`, `\move`, [`\mover`](tags.md#polar-move), [`\moves3`](tags.md#spline-move) and [`\jitter`](tags.md#shaking), or let an Aegisub script write the lines.
- **`clipstyle`:** a vector clip cannot be turned or scaled from code. [`\movevc`](tags.md#moveable-vector-clip) moves one, and with [`\mask`](tags.md#mattes-mask) any other line can cut the letters or fade them.
- **`line.id`:** a formula does not know which line it is on. Give lines that should differ a value of their own.
- **A log:** a formula cannot write one.

### What is new

A tag can do things the Lua extension could not: draw beyond the letters with `on layer`, blur and glow with [passes](made-tags.md#passes), let smoke or ink flow with [sims](made-tags.md#simulations), and move thousands of grains as [particles](made-tags.md#particles-tags-with-a-program). The [samples](samples/README.md) show each of them.

**How fast:** each of the three lines alone at 1280×720, in Arial 120: a frame of the stripes took about 11 milliseconds with Lua and 4 with the formula, the wave 8 and 7, the sway 7 and 9.

## The Lua extension of r5.2.7b

Below is the [wiki page](https://github.com/computerfan/VSFilterMod/wiki/Lua-Extension) as it stands, after what the wiki's page on tags says.

`\lua(somemethod, args)`

`\somemethod(args)`

Used to custom tag and call _somemethod_ function defined in a Lua file.

### Introduction
Lua extension allows:
- redefinition line style from lua script;
- definition of vector clip style (rotation, scaling, shearing);
- editing points position before rasterizing;
- coloring subtitles.

### Binding .lua to .ass file
Lua script can be attached to ass file in header with such line:

`Lua: <filename>`


Log file with errors can be setup with such line:

`LuaLog: <filename>`


Example:
```
[Script Info]
...
PlayResX: 640
PlayResY: 480
LuaLog: animate.txt
Lua: animate.lua
...
[V4+ Styles]
```

### Initialization of script
After loading vsfilter call "init" function without any arguments (if it exists):
```
function init()

end
```

### Custom tag realization
All global function after loading can be used as tags:
```
function somemethod(line,args) -- \somemethod(123) or \lua(somemethod,123)

end
```

Arguments of tag function:
 * line - table with current line information:
    * "time" - time from start of line;
    * "start" - line start time;
    * "end" - line end time;
    * "length" - line duration;
    * "id" - line unique index;
    * ["animate"] - (0..1) percent of animation through \t tag (only for tags inside \t) 
    * "user" - table with user data for this line

 * args - all tag arguments (as strings) from subtitle file
\somemethod(123, 22, adf) call in lua as somemethod(line, "123", "22", "adf")

Function should return table with new line style information (only needed fields):
 * "style" - table with new style information:
    * "fs"        (number) - font size (\fs)
    * "bold"      (bool)   - bold (\b)
    * "italic"    (bool)   - italic (\i)
    * "underline" (bool)   - underline (\u)
    * "strikeout" (bool)   - strikeout (\s)
    * "blur"      (number) - gaussian blur (\blur)
    * "be"        (number) - edge blur (\be)
    * "frx"       (number) - rotation x (\frx)
    * "fry"       (number) - rotation y (\fry)
    * "frz"       (number) - rotation z (\frz)
    * "fax"       (number) - shearing x (\fax)
    * "fay"       (number) - shearing y (\fay)
    * "fscx"      (number) - scale x (\fscx)
    * "fscy"      (number) - scale y (\fscy)
    * "fsc"       (number) - scale (\fsc)
    * "shadx"     (number) - shadow x (\shadx)
    * "shady"     (number) - shadow y (\shady)
    * "shad"      (number) - shadow (\shad)
    * "bordx"     (number) - outline size x (\bordx)
    * "bordy"     (number) - outline size y (\bordy)
    * "bord"      (number) - outline size (\bord)
    * "a1"        (number) - primary alpha (\1a)
    * "a2"        (number) - secondary alpha (\2a)
    * "a3"        (number) - outline alpha (\3a)
    * "a4"        (number) - shadow alpha (\4a)
    * "c1"        (number) - primary color (\1c)
    * "c2"        (number) - secondary color (\2c)
    * "c3"        (number) - outline color (\3c)
    * "c4"        (number) - shadow color (\4c)
    * "rndx"      (number) - random x (\rndx)
    * "rndy"      (number) - random y (\rndy)
    * "rndz"      (number) - random z (\rndz)
    * "rnd"       (number) - random (\rnd)
    * "fsp"       (number) - horisontal spacing (\fsp)
    * "fsvp"      (number) - vertical spacing (\fsvp)
    * "frs"       (number) - symbol rotation (\frs)

 * "pos" - table with new line position
    * "x"         (number) - x position
    * "y"         (number) - y position

 * "org" - table with new line origin
    - "x"         (number) - x origin position
    - "y"         (number) - y origin position

 * "vcpos" - table with new vector clip position
    * "x"         (number) - x vc position
    * "y"         (number) - y vc position

 * "user" - user table with any data, will be transmitted to all next functions of this line as argument (line.user)

 * "beforetransform" (string) - custom point transformation function name, which called before main transformation function;
 * "aftertransform"  (string) - custom point transformation function name, which called after main transformation function;
 * "customtransform" (string) - custom point transformation function name, which called instead main transformation function;
 * "clipstyle"       (string) - custom clip style definition function name;
 * "renderer"        (string) - custom colorizer function name.

### Custom transform realization
Custom transform function can be called before, instead and after vsfilter transformation function (void CWord::Transform(CPoint org)).
Function would be called for every point in path.
```
function customtransform(line)

end
```

All coordinates (x and y) are multiplied by 8 (overscale).
Arguments of transform function:
line - table with current line information:
 * "layer" - active layer: 1 - text, 3 - outline, 4 - shadow, 5 - opaque box, 6 - clip;
    * "id"    - line unique index;
    * "minx"  - minimal x value
    * "miny"  - minimal y value
    * "maxx"  - maximal x value
    * "maxy"  - maximal y value

    * "frx"   - x rotation angle (degree)
    * "fry"   - y rotation angle (degree)
    * "frz"   - z rotation angle (degree)

    * "fscx"  - x scale (100 == normal)
    * "fscy"  - y scale (100 == normal)
    
    * "fax"   - x shearing
    * "fay"   - y shearing

  * "size"  - table with size information:
    * "w"   - width
    * "h"   - height

  * "pos"   - table with point position
    * "x"   - x coordinate
    * "y"   - y coordinate
    * "z"   - z coordinate

  * "org"   - table with line origin
    * "x"   - x coordinate
    * "y"   - y coordinate

  * "user"  - table with user info (please, get and modify table from line.user, if it exists)

Function should return table with new point position:
 * "x" (number) - new x coordinate
 * "y" (number) - new y coordinate

### Clip styling realization
Adjusting inacccesible from ass-subtitles vector clip style options.
```
function clipstyling(line)

end
```

Arguments of transform function:
line - table with current line information:
- "id"    - line unique index;
- "user"  - table with user info.

Function should return table with new line style information (only needed fields):
 * "style" - table with new style information:
    * "frx"       (number) - rotation x (\frx)
    * "fry"       (number) - rotation y (\fry)
    * "frz"       (number) - rotation z (\frz)
    * "fax"       (number) - shearing x (\fax)
    * "fay"       (number) - shearing y (\fay)
    * "fscx"      (number) - scale x (\fscx)
    * "fscy"      (number) - scale y (\fscy)
    * "fsc"       (number) - scale (\fsc)
    * "rndx"      (number) - random x (\rndx)
    * "rndy"      (number) - random y (\rndy)
    * "rndz"      (number) - random z (\rndz)
    * "rnd"       (number) - random (\rnd)

 * "pos" - table with new line position
    * "x"         (number) - x position
    * "y"         (number) - y position

 * "org" - table with new line origin
    * "x"         (number) - x origin position
    * "y"         (number) - y origin position

    * "user" - user table with any data, will be transmitted to all next functions of this line as argument (line.user)

    * "beforetransform" (string) - custom point transformation function name, which called before main transformation function (for vector clip);
    * "aftertransform"  (string) - custom point transformation function name, which called after main transformation function (for vector clip);
    * "customtransform" (string) - custom point transformation function name, which called instead main transformation function (for vector clip);

### Colorizing realization

Function for specifying individual pixels color.
```
function colorizer(line,rend)

end
```

Arguments of colorizer function:
 * "line" - line options
     * "id"     - line unique index;
     * "layer"  - active layer: 1 - text, 3 - outline, 4 - shadow, 5 - opaque box;
     * "width"  - image width;
     * "height" - image height;
     * "gran"   - position of border (in \k tag) between primary and secondary colors;
     * "c1"     - primary color;
     * "c2"     - secondary color;
     * "a1"     - primary alpha;
     * "a2"     - secondary alpha;
     * "user"   - table with user info.

 * "rend" - renderer object
     * "get"    - function for getting color from surface (local alpha, color = rend:get(x,y))
     * "mix"    - function for mixing specified color with color from surface (rend:mix(x, y, color, alpha))
