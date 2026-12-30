# Capabilities, state and calls

Three functions print what the library knows, one line per call of the function you pass, or to the console with `NULL`:

    static void to_file(const char *line) { fprintf(log, "%s\n", line); }

    vglPrintCapabilities(to_file); // what works, how, and with which limits
    vglPrintState(to_file);        // state for the next draw, bound textures and attributes, free memory
    vglPrintCalls(to_file);        // the last 256 different calls, only with HAVE_CALL_LOG=1

## Capabilities

`vglGetCapability("glCompressedTexSubImage2D")` returns one entry, `vglGetCapabilities(&count)` all of them. Each has a level and mostly a
note:

| Level | Meaning |
|---|---|
| `VGL_NATIVE` | The GPU does it |
| `VGL_EMULATED` | Right result, but with additional work of the CPU or the GPU |
| `VGL_PARTIAL` | Works within the limits in the note |
| `VGL_UNSUPPORTED` | Missing, or without any effect |

The table in `source/diagnostics.c` is written by hand and follows the flags the library was built with. A test compares every
function in it with `vglGetProcAddress`. Names the table does not know return `NULL`; that says nothing about the function.
`glGetString(GL_EXTENSIONS)` is unchanged, because ports decide by it. It is more generous than the table: `GL_EXT_debug_marker`, for
example, is there although `glInsertEventMarkerEXT` is missing.

## Calls

With `HAVE_CALL_LOG=1` the compiler reports each function of the library when it starts and ends. The log keeps the calls of the
application with the frame number, how often a call was repeated, and the error it set:

    frame 0: glDepthMask x3
    frame 0: glEnable set GL_INVALID_ENUM

Not included: parameters (`LOG_ERRORS=1` prints the wrong ones), and calls from other threads than the first one that used the
library. Some `vgl` functions appear as an address. This makes every call slower, so do not use it to measure speed or in a
release. An application that uses `-finstrument-functions` itself cannot be linked with such a library.

## Log

With `LOG_ERRORS=1` the library logs its errors to the console. `vglSetLogCallback(to_file)` sends them to your function instead.

## Time

With `HAVE_TIMING=1` the library measures itself:

    vglCallTime times[VGL_TIME_NUM];
    vglGetCallTimes(times); // calls of sceGxm since the last time, and the microseconds the CPU spent in them

    vglTraceScenes(GL_TRUE);  // from now on the GPU does one scene after the other
    vglTagScene(number);      // a mark of your own for the scene of the next draw
    const vglSceneTime *scenes = vglGetSceneTimes(&count); // size, draws, microseconds and mark of each scene

Tracing is much slower than ordinary drawing, but it shows which pass costs how much. With `glFlush` before a draw that draw gets a
scene of its own; this adds the time to load and store the picture. Without the flag the functions exist and return nothing.
