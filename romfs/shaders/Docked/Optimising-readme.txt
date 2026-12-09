OPTIMISED SHADERS - faster to start on the Switch
=================================================

Put each file in the same folder as the original it replaces:
  Docked/lowres : Bacterium.frag, Complex Spinner.frag
  Docked/720p   : Abstract Glassy Field.frag, Cellular Tunnel.frag, Companion Cube.frag

Why they were slow to start: the Switch driver compiles the shader when it loads, and it copies every
function call and every short loop in full. A scene function that is called from lots of places (marching,
normals, ambient occlusion, shadows, bump maps...) is therefore copied dozens of times.

What was changed (the look is kept):
  Bacterium             anti-aliasing shaded the whole scene up to 5 times per pixel; now it shades once
  Complex Spinner       the reflection ray had its own copy of the march + normal; now both use one loop
  Companion Cube        the heart-shaped texture was copied 10 times; 5 now, and shared between bump taps
  Cellular Tunnel       noise sampled once and shared; the normal and fine-curvature probes share the same 4 samples
  Abstract Glassy Field half the noise hashing; fewer AO/normal taps; AO and shadow loops written so the driver keeps them as loops

Measured on my side (a software renderer, so the numbers are a stand-in for the Switch's compiler):
  compile time   Bacterium -54%, Complex Spinner -42%, Cellular Tunnel -31%, Companion Cube -29%, Glassy Field -17%
  picture        Companion Cube and Complex Spinner identical (0.0-0.1 / 255), Glassy Field 0.5 / 255, Cellular Tunnel ~7 / 255



Use this folder for files that run crap in handheld mode.
Force heavy duty cpu shaders to run at low res by putting those shaders in the lowres folder.
Shaders the run slow in 1080p in settings should be forced to run at low res or in 720p mode.

Ideally in settings you should just set docked mode to use 720p, but we can keep 1080p mode for testing how heavy a shader runs at without needing to use any other plugin to test.