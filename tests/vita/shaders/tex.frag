precision highp float;
varying vec4 v_color;
uniform sampler2D image;
uniform vec4 tint;
void main() { gl_FragColor = texture2D(image, v_color.xy) * tint; }
