// From WebGL Water, http://madebyevan.com/webgl-water/
// Copyright 2011 Evan Wallace, released under the MIT license
attribute vec4 vertex;
varying vec2 coord;
void main() {
  coord = vertex.xy * 0.5 + 0.5;
  gl_Position = vec4(vertex.xyz, 1.0);
}
