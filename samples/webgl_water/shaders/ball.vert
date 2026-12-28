// From WebGL Water, http://madebyevan.com/webgl-water/
// Copyright 2011 Evan Wallace, released under the MIT license
attribute vec4 vertex;
uniform mat4 mvp;
varying vec3 position;
void main() {
  position = sphereCenter + vertex.xyz * sphereRadius;
  gl_Position = mvp * vec4(position, 1.0);
}
