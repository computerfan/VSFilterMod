# Movement

What *text*, *line* and *fixed* mean, and how the pictures were made, is in [Reading the pages](../tags.md#reading-the-pages). All tags are in the [list](../tags.md).

## Polar move

> Since r1. *Changed in r5:* the line stays at the right place after the movement ends.

`\mover(x1,y1,x2,y2,angle1,angle2,radius1,radius2[,t1,t2])`

It works like \move but now it's possible to use rounded, oval or spiral trajectories.

*Example*

`\mover(10,10,60,60,0,0,0,0)` — it's equivalent to \move(10,10,60,60).
   
`\mover(0,0,0,0,-90,0,150,150)` — moves relatively to upper left screen corner along an arc of a circle (-90,0) with radius 150 points.

## Spline-move

> Since r1.

`\moves3(x1,x2,x2,y2,x3,y3[,t1,t2])`

`\moves4(x1,x2,x2,y2,x3,y3,x4,y4[,t1,t2])`
 
It moves subtitle by spline curve trajectory. Functions with three or four base points are available, they produce cubic or bicubic Bezier curve trajectory.

## Shaking

> Since r1. *Changed in r5.3.1-vmod:* the offsets are in script pixels. Without `period` the line shakes at every frame.

`\jitter(left,right,up,down,period[,seed])`

It performs subtitle position shaking. First four parameters adjust maximum offset in every direction, fifth parameter sets shaking period in milliseconds, sixth parameter sets the initial seed for random number generator so the form shaking will not change upon calls. Animatable by \t.

## Moveable vector clip

> Since r1. *Changed in r5.3.1-vmod:* `t1` and `t2` are milliseconds at any video size.

`\movevc(x1,y1)`
 
`\movevc(x1,y1,x2,y2[,t1,t2])`

It moves vector clips (\clip, \iclip) independently to subtitles (unaffected by \move or \pos). Parameters are same to \move. Pixel precision.

*Example*

`{\pos(80,140)\movevc(0,-60,0,60)\clip(m 46 84 l 120 141 146 206 188 144 268 102 155 130)}Nya`

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/14.gif)

## Moving origin

`\org(x1,y1,x2,y2[,t1,t2])`

Moves the point the line turns about, as `\move` moves the line. Since r1. *Changed in r5.3.1-vmod:* `t1` and `t2` are milliseconds at any video size. Before, they were taken far too long, so that the movement hardly began.

## Position with depth

> Since r5.3.1-vmod.

`\pos(x,y,z)`, line

`\pos` and `\z` in one.
