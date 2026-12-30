precision highp float;
varying vec4 v_color;
uniform highp sampler2D image; // Compiled with --no-half: a depth buffer cannot be read with 16 bits
uniform vec4 tint;
void main() { gl_FragColor = vec4(texture2D(image, v_color.xy).x, 0.0, 0.0, 1.0) * tint; }
