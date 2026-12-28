// From WebGL Water, http://madebyevan.com/webgl-water/
// Copyright 2011 Evan Wallace, released under the MIT license
varying vec3 position;

void main() {
  float waterLevel;
  vec3 color = getColor(position, false, ANYWHERE, waterLevel);
  vec3 tinted = color * underwaterColor * 1.2;
  bool underWater = position.y < waterLevel;
  gl_FragColor = vec4(underWater ? tinted : color, 1.0);
}
