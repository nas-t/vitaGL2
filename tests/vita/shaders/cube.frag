precision highp float;
varying vec4 v_color;
uniform samplerCube image;
void main() { gl_FragColor = textureCube(image, v_color.xyz); }
