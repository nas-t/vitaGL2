// From WebGL Water, http://madebyevan.com/webgl-water/
// Copyright 2011 Evan Wallace, released under the MIT license
uniform sampler2D state;
uniform vec2 delta;
varying vec2 coord;
void main() {
  /* get vertex info */
  vec4 info = texture2D(state, coord);

  /* update the normal */
  vec3 dx = vec3(delta.x, texture2D(state, vec2(coord.x + delta.x, coord.y)).r - info.r, 0.0);
  vec3 dy = vec3(0.0, texture2D(state, vec2(coord.x, coord.y + delta.y)).r - info.r, delta.y);
  info.ba = normalize(cross(dy, dx)).xz;

  gl_FragColor = info;
}
