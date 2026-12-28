// From WebGL Water, http://madebyevan.com/webgl-water/
// Copyright 2011 Evan Wallace, released under the MIT license
uniform vec3 eye;
varying vec3 position;
uniform samplerCube sky;

/* A ray that goes up from the surface: ball, rim of the pool or sky */
vec3 getUpperColor(vec3 origin, vec3 ray) {
  float unused;
  float q = intersectSphere(origin, ray, sphereCenter, sphereRadius);
  vec2 t = intersectCube(origin, ray, vec3(-1.0, -poolHeight, -1.0), vec3(1.0, 2.0, 1.0));
  bool onSphere = q < 1.0e6;
  float way = onSphere ? q : t.y;
  vec3 hit = origin + ray * way;
  vec3 color = getColor(hit, onSphere, ABOVE, unused);
  vec3 skyColor = textureCube(sky, ray).rgb;
  skyColor += vec3(pow(max(0.0, dot(light, ray)), 5000.0)) * vec3(10.0, 8.0, 6.0);
  /* above the rim, and not the ball */
  float open = min(hit.y - 2.0 / 12.0, q - 1.0e6);
  return open >= 0.0 ? skyColor : color;
}

/* A ray that goes down from the surface: ball or pool */
vec3 getLowerColor(vec3 origin, vec3 ray) {
  float unused;
  float q = intersectSphere(origin, ray, sphereCenter, sphereRadius);
  vec2 t = intersectCube(origin, ray, vec3(-1.0, -poolHeight, -1.0), vec3(1.0, 2.0, 1.0));
  bool onSphere = q < 1.0e6;
  float way = onSphere ? q : t.y;
  return getColor(origin + ray * way, onSphere, BELOW, unused);
}

void main() {
  vec2 coord = position.xz * 0.5 + 0.5;
  vec4 info = texture2D(water, coord);

  /* make water look more "peaked" */
  for (int i = 0; i < 3; i++) {
    coord += info.ba * 0.008;
    info = texture2D(water, coord);
  }

  vec3 normal = vec3(info.b, sqrt(1.0 - dot(info.ba, info.ba)), info.a);
  vec3 incomingRay = normalize(position - eye);

#ifdef UNDERWATER
  normal = -normal;
  vec3 reflectedRay = reflect(incomingRay, normal);
  vec3 refractedRay = refract(incomingRay, normal, IOR_WATER / IOR_AIR);
  float fresnel = mix(0.5, 1.0, cubed(1.0 - dot(normal, -incomingRay)));

  vec3 reflectedColor = getLowerColor(position, reflectedRay) * underwaterColor;
  vec3 refractedColor = getUpperColor(position, refractedRay) * vec3(0.8, 1.0, 1.1);

  gl_FragColor = vec4(mix(reflectedColor, refractedColor, (1.0 - fresnel) * length(refractedRay)), 1.0);
#else
  vec3 reflectedRay = reflect(incomingRay, normal);
  vec3 refractedRay = refract(incomingRay, normal, IOR_AIR / IOR_WATER);
  float fresnel = mix(0.25, 1.0, cubed(1.0 - dot(normal, -incomingRay)));

  vec3 reflectedColor = getUpperColor(position, reflectedRay);
  vec3 refractedColor = getLowerColor(position, refractedRay) * abovewaterColor;

  gl_FragColor = vec4(mix(refractedColor, reflectedColor, fresnel), 1.0);
#endif
}
