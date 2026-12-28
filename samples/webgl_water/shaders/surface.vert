// From WebGL Water, http://madebyevan.com/webgl-water/
// Copyright 2011 Evan Wallace, released under the MIT license
attribute vec4 vertex;
uniform mat4 mvp;
uniform sampler2D water;
varying vec3 position;
void main() {
  vec4 info = texture2D(water, vertex.xy * 0.5 + 0.5);
  position = vertex.xzy;
  position.y += info.r;
  gl_Position = mvp * vec4(position, 1.0);
}
