# WebGL Water on the PS Vita

![Picture from a PS Vita](screenshot.jpg)

A pool with a simulated water surface, ray traced reflections and refractions, caustics and soft shadows. It uses what
OpenGL ES 2.0 applications need: shaders in GLSL ES 1.00, half float render targets, textures in the vertex shader, cube
maps, derivatives. All shaders are compiled on the PC with vita-shaderc, so `libshacccg.suprx` is not needed.

`VITASDK` and `VITA_SHADERC` (commit `05d1e7f` or newer) must be set:

    python samples/webgl_water/build.py      ->  build/water/webgl_water.vpk (title id VGL2WATER)

| Control | Effect |
|---|---|
| Touch the water | waves |
| Touch the ball | move it |
| Touch beside the pool, left stick | turn the camera |
| Cross | the ball falls or floats |
| Start | end |
| Nothing for 8 seconds | runs on its own |

`ux0:data/vglwater/log.txt` gets the frame rate and the GPU time of the parts. Measured on a Vita at 720 x 408 pixels:
34 to 37 frames per second.

## Changes to the original

* No conditional jumps in the pixel shaders and the texture reads in front of all choices. The first version with
  jumps, close to the original, hung the GPU; the version without them does not. The exact cause is not known.
* 3 instead of 5 steps for the peaks of the waves, a smaller caustics texture (256) and coarser meshes.
* A demo mode, and a simulation speed that does not depend on the frame rate.

## Origin

[WebGL Water](http://madebyevan.com/webgl-water/) by Evan Wallace, commit `73eda8b` of
[evanw/webgl-water](https://github.com/evanw/webgl-water):

> Copyright 2011 Evan Wallace. Released under the MIT license.

The tile texture is from [zooboing on Flickr](http://www.flickr.com/photos/zooboing/3682834083/). Its licence has not been
checked yet; do that before publishing the picture.
